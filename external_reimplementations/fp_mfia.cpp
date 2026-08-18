/*
 * FP-MFIA optimized v3 (single-threaded), independent C++17 reimplementation.
 * NOT the original authors' implementation.
 *
 * v3 improvements over v2:
 *  - builds conditional FP-trees directly from header chains (no WeightedPath base);
 *  - epoch-stamped reusable support/remapping workspaces;
 *  - reusable FP-tree and vector pools by recursion depth;
 *  - mutable DFS prefix (push/pop instead of copying each branch);
 *  - O(1) single-path detection through a branching-node counter;
 *  - compact contiguous nodes, mapped input, direct integer parser, and
 *    signature-filtered exact maximality repository retained from v2.
 *
 * Usage:
 *   FP_MFIA_64_static_opt_v3.exe DATASET MIN_SUPPORT OUTPUT
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using Item = std::uint32_t;
using Count = std::uint64_t;
static constexpr std::uint32_t NIL = std::numeric_limits<std::uint32_t>::max();

class MappedFile {
public:
    explicit MappedFile(const std::string& path) {
#ifdef _WIN32
        file_ = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open input file: " + path);
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(file_, &sz)) throw std::runtime_error("Cannot get input size");
        size_ = static_cast<std::size_t>(sz.QuadPart);
        mapping_ = CreateFileMappingA(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping_) throw std::runtime_error("Cannot create file mapping");
        data_ = static_cast<const char*>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
        if (!data_) throw std::runtime_error("Cannot map input file");
#else
        fd_ = open(path.c_str(), O_RDONLY);
        if (fd_ < 0) throw std::runtime_error("Cannot open input file: " + path);
        struct stat st{};
        if (fstat(fd_, &st) != 0) throw std::runtime_error("Cannot stat input file");
        size_ = static_cast<std::size_t>(st.st_size);
        data_ = size_ ? static_cast<const char*>(mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0)) : nullptr;
        if (size_ && data_ == MAP_FAILED) throw std::runtime_error("Cannot map input file");
#endif
    }

    ~MappedFile() {
#ifdef _WIN32
        if (data_) UnmapViewOfFile(data_);
        if (mapping_) CloseHandle(mapping_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
        if (data_ && size_) munmap(const_cast<char*>(data_), size_);
        if (fd_ >= 0) close(fd_);
#endif
    }

    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    const char* data() const { return data_; }
    std::size_t size() const { return size_; }

private:
    const char* data_{nullptr};
    std::size_t size_{0};
#ifdef _WIN32
    HANDLE file_{INVALID_HANDLE_VALUE};
    HANDLE mapping_{nullptr};
#else
    int fd_{-1};
#endif
};

class TransactionScanner {
public:
    TransactionScanner(const char* data, std::size_t size) : p_(data), end_(data + size) {}

    bool next(std::vector<Item>& tx) {
        tx.clear();
        while (p_ < end_) {
            while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r')) ++p_;
            if (p_ >= end_) break;
            if (*p_ == '\n') {
                ++p_;
                if (!tx.empty()) return true;
                continue;
            }
            if (*p_ < '0' || *p_ > '9') {
                ++p_;
                continue;
            }
            std::uint64_t value = 0;
            while (p_ < end_ && *p_ >= '0' && *p_ <= '9') {
                value = value * 10u + static_cast<unsigned>(*p_ - '0');
                ++p_;
            }
            if (value > std::numeric_limits<Item>::max())
                throw std::runtime_error("Item identifier exceeds uint32_t range");
            tx.push_back(static_cast<Item>(value));
        }
        return !tx.empty();
    }

private:
    const char* p_;
    const char* end_;
};

struct DatabaseInfo {
    Count transactions{0};
    Item max_item{0};
    std::vector<Count> support;
    std::size_t distinct_items{0};
};

static DatabaseInfo first_pass(const MappedFile& file) {
    DatabaseInfo info;
    TransactionScanner scanner(file.data(), file.size());
    std::vector<Item> tx;
    tx.reserve(128);

    while (scanner.next(tx)) {
        std::sort(tx.begin(), tx.end());
        tx.erase(std::unique(tx.begin(), tx.end()), tx.end());
        ++info.transactions;
        for (Item item : tx) {
            if (item >= info.support.size())
                info.support.resize(static_cast<std::size_t>(item) + 1, 0);
            if (info.support[item]++ == 0) ++info.distinct_items;
            if (item > info.max_item) info.max_item = item;
        }
    }
    return info;
}

struct GlobalOrder {
    std::vector<Item> rank_to_original;
    std::vector<std::int32_t> original_to_rank;
    std::vector<Count> support_by_rank;
};

static GlobalOrder build_global_order(const DatabaseInfo& info, Count min_support) {
    std::vector<std::pair<Item, Count>> frequent;
    frequent.reserve(info.distinct_items);
    for (std::size_t i = 0; i < info.support.size(); ++i) {
        if (info.support[i] >= min_support)
            frequent.emplace_back(static_cast<Item>(i), info.support[i]);
    }

    std::sort(frequent.begin(), frequent.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });

    GlobalOrder order;
    order.rank_to_original.reserve(frequent.size());
    order.support_by_rank.reserve(frequent.size());
    order.original_to_rank.assign(info.support.size(), -1);

    for (std::size_t rank = 0; rank < frequent.size(); ++rank) {
        order.rank_to_original.push_back(frequent[rank].first);
        order.support_by_rank.push_back(frequent[rank].second);
        order.original_to_rank[frequent[rank].first] = static_cast<std::int32_t>(rank);
    }
    return order;
}

struct FPNode {
    Item item{0};
    Count count{0};
    std::uint32_t parent{NIL};
    std::uint32_t first_child{NIL};
    std::uint32_t next_sibling{NIL};
    std::uint32_t next_header{NIL};
};

struct HeaderEntry {
    Count support{0};
    std::uint32_t head{NIL};
    std::uint32_t tail{NIL};
};

class FPTree {
public:
    explicit FPTree(std::size_t item_count = 0, std::size_t reserve_nodes = 0) {
        reset(item_count, reserve_nodes);
    }

    void reset(std::size_t item_count, std::size_t reserve_nodes = 0) {
        header_.assign(item_count, HeaderEntry{});
        nodes_.clear();
        if (reserve_nodes > nodes_.capacity()) nodes_.reserve(reserve_nodes);
        nodes_.push_back(FPNode{}); // root
        branching_nodes_ = 0;
    }

    bool empty() const { return nodes_[0].first_child == NIL; }
    bool is_single_path() const { return branching_nodes_ == 0; }
    const std::vector<FPNode>& nodes() const { return nodes_; }
    const std::vector<HeaderEntry>& header() const { return header_; }
    std::size_t node_count() const { return nodes_.size(); }
    std::size_t item_count() const { return header_.size(); }

    void insert(const std::vector<Item>& tx, Count weight = 1) {
        std::uint32_t parent = 0;
        for (Item item : tx) {
            std::uint32_t child = find_child_mtf(parent, item);
            if (child == NIL) {
                const bool already_had_child = nodes_[parent].first_child != NIL;
                child = static_cast<std::uint32_t>(nodes_.size());
                FPNode node;
                node.item = item;
                node.count = weight;
                node.parent = parent;
                node.next_sibling = nodes_[parent].first_child;
                nodes_.push_back(node);
                nodes_[parent].first_child = child;
                if (already_had_child) ++branching_nodes_;

                HeaderEntry& h = header_[item];
                if (h.head == NIL) {
                    h.head = h.tail = child;
                } else {
                    nodes_[h.tail].next_header = child;
                    h.tail = child;
                }
            } else {
                nodes_[child].count += weight;
            }
            header_[item].support += weight;
            parent = child;
        }
    }

    void extract_single_path(std::vector<std::pair<Item, Count>>& path) const {
        path.clear();
        std::uint32_t current = 0;
        while (nodes_[current].first_child != NIL) {
            current = nodes_[current].first_child;
            path.emplace_back(nodes_[current].item, nodes_[current].count);
        }
    }

private:
    std::vector<FPNode> nodes_;
    std::vector<HeaderEntry> header_;
    std::uint32_t branching_nodes_{0};

    std::uint32_t find_child_mtf(std::uint32_t parent, Item item) {
        std::uint32_t previous = NIL;
        std::uint32_t current = nodes_[parent].first_child;
        while (current != NIL) {
            if (nodes_[current].item == item) {
                if (previous != NIL) {
                    nodes_[previous].next_sibling = nodes_[current].next_sibling;
                    nodes_[current].next_sibling = nodes_[parent].first_child;
                    nodes_[parent].first_child = current;
                }
                return current;
            }
            previous = current;
            current = nodes_[current].next_sibling;
        }
        return NIL;
    }
};

static FPTree build_initial_tree(const MappedFile& file,
                                 const GlobalOrder& order,
                                 Count transaction_count) {
    const std::size_t reserve_nodes = static_cast<std::size_t>(
        std::min<Count>(transaction_count * 6 + 1, 12000000ULL));
    FPTree tree(order.rank_to_original.size(), reserve_nodes);

    TransactionScanner scanner(file.data(), file.size());
    std::vector<Item> raw;
    std::vector<Item> ranks;
    raw.reserve(128);
    ranks.reserve(128);

    while (scanner.next(raw)) {
        ranks.clear();
        for (Item item : raw) {
            if (item < order.original_to_rank.size()) {
                const std::int32_t rank = order.original_to_rank[item];
                if (rank >= 0) ranks.push_back(static_cast<Item>(rank));
            }
        }
        if (ranks.empty()) continue;
        std::sort(ranks.begin(), ranks.end());
        ranks.erase(std::unique(ranks.begin(), ranks.end()), ranks.end());
        tree.insert(ranks);
    }
    return tree;
}

struct ConditionalWorkspace {
    std::vector<Count> support;
    std::vector<std::uint32_t> support_stamp;
    std::vector<std::int32_t> parent_to_local;
    std::vector<std::uint32_t> map_stamp;
    std::vector<Item> touched;
    std::vector<Item> reverse_path;
    std::vector<Item> projected;
    std::uint32_t epoch{0};

    void ensure(std::size_t n) {
        if (support.size() < n) {
            support.resize(n, 0);
            support_stamp.resize(n, 0);
            parent_to_local.resize(n, -1);
            map_stamp.resize(n, 0);
        }
    }

    std::uint32_t next_epoch() {
        ++epoch;
        if (epoch == 0) {
            std::fill(support_stamp.begin(), support_stamp.end(), 0);
            std::fill(map_stamp.begin(), map_stamp.end(), 0);
            epoch = 1;
        }
        return epoch;
    }
};

static bool build_conditional_tree_direct(const FPTree& parent,
                                          Item suffix,
                                          Count min_support,
                                          FPTree& output,
                                          std::vector<Item>& local_to_parent,
                                          ConditionalWorkspace& ws,
                                          std::uint64_t& ancestor_visits) {
    const std::size_t parent_item_count = parent.item_count();
    ws.ensure(parent_item_count);
    const std::uint32_t epoch = ws.next_epoch();
    ws.touched.clear();

    const auto& nodes = parent.nodes();
    const HeaderEntry& suffix_header = parent.header()[suffix];
    std::size_t estimated_nodes = 1;

    // Pass 1: conditional supports directly over ancestor chains.
    for (std::uint32_t node_idx = suffix_header.head;
         node_idx != NIL;
         node_idx = nodes[node_idx].next_header) {
        const Count weight = nodes[node_idx].count;
        for (std::uint32_t p = nodes[node_idx].parent; p != 0 && p != NIL; p = nodes[p].parent) {
            const Item item = nodes[p].item;
            if (ws.support_stamp[item] != epoch) {
                ws.support_stamp[item] = epoch;
                ws.support[item] = 0;
                ws.touched.push_back(item);
            }
            ws.support[item] += weight;
            ++estimated_nodes;
            ++ancestor_visits;
        }
    }

    std::vector<std::pair<Item, Count>> frequent;
    frequent.reserve(ws.touched.size());
    for (Item item : ws.touched) {
        if (ws.support[item] >= min_support)
            frequent.emplace_back(item, ws.support[item]);
    }
    if (frequent.empty()) return false;

    std::sort(frequent.begin(), frequent.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });

    local_to_parent.clear();
    local_to_parent.reserve(frequent.size());
    for (std::size_t local = 0; local < frequent.size(); ++local) {
        const Item parent_item = frequent[local].first;
        local_to_parent.push_back(parent_item);
        ws.parent_to_local[parent_item] = static_cast<std::int32_t>(local);
        ws.map_stamp[parent_item] = epoch;
    }

    output.reset(frequent.size(), estimated_nodes);
    ws.reverse_path.reserve(parent_item_count);
    ws.projected.reserve(frequent.size());

    // Pass 2: project each ancestor path and insert it immediately.
    for (std::uint32_t node_idx = suffix_header.head;
         node_idx != NIL;
         node_idx = nodes[node_idx].next_header) {
        ws.reverse_path.clear();
        for (std::uint32_t p = nodes[node_idx].parent; p != 0 && p != NIL; p = nodes[p].parent)
            ws.reverse_path.push_back(nodes[p].item);

        ws.projected.clear();
        for (auto it = ws.reverse_path.rbegin(); it != ws.reverse_path.rend(); ++it) {
            const Item parent_item = *it;
            if (ws.map_stamp[parent_item] == epoch)
                ws.projected.push_back(static_cast<Item>(ws.parent_to_local[parent_item]));
        }
        if (ws.projected.empty()) continue;

        // The local order is conditional-support order, so projection may need reordering.
        std::sort(ws.projected.begin(), ws.projected.end());
        output.insert(ws.projected, nodes[node_idx].count);
    }
    return !output.empty();
}

struct Pattern {
    std::vector<Item> items;
    Count support{0};
    std::uint64_t signature{0};
};

static std::uint64_t pattern_signature(const std::vector<Item>& items) {
    std::uint64_t result = 0;
    for (Item item : items) {
        const std::uint64_t hash = static_cast<std::uint64_t>(item) * 11400714819323198485ull;
        result |= 1ull << (hash >> 58);
    }
    return result;
}

class MFIRepository {
public:
    bool has_superset(const std::vector<Item>& candidate) const {
        const std::uint64_t candidate_signature = pattern_signature(candidate);
        for (const Pattern& pattern : patterns_) {
            if (pattern.items.size() < candidate.size()) continue;
            if ((pattern.signature & candidate_signature) != candidate_signature) continue;
            if (std::includes(pattern.items.begin(), pattern.items.end(),
                              candidate.begin(), candidate.end()))
                return true;
        }
        return false;
    }

    void add(std::vector<Item> candidate, Count support) {
        std::sort(candidate.begin(), candidate.end());
        candidate.erase(std::unique(candidate.begin(), candidate.end()), candidate.end());
        if (has_superset(candidate)) return;

        const std::uint64_t candidate_signature = pattern_signature(candidate);
        std::size_t write = 0;
        for (std::size_t i = 0; i < patterns_.size(); ++i) {
            const bool is_subset =
                patterns_[i].items.size() <= candidate.size() &&
                ((patterns_[i].signature & candidate_signature) == patterns_[i].signature) &&
                std::includes(candidate.begin(), candidate.end(),
                              patterns_[i].items.begin(), patterns_[i].items.end());
            if (!is_subset) {
                if (write != i) patterns_[write] = std::move(patterns_[i]);
                ++write;
            }
        }
        patterns_.resize(write);
        patterns_.push_back({std::move(candidate), support, candidate_signature});
    }

    const std::vector<Pattern>& patterns() const { return patterns_; }

private:
    std::vector<Pattern> patterns_;
};

class Miner {
public:
    Miner(Count min_support, const GlobalOrder& order)
        : min_support_(min_support), order_(order) {}

    void mine(const FPTree& tree) {
        prefix_.clear();
        mine_tree(tree, order_.rank_to_original, 0);
    }

    const MFIRepository& repository() const { return repository_; }
    std::uint64_t recursive_calls() const { return recursive_calls_; }
    std::uint64_t conditional_trees() const { return conditional_trees_; }
    std::uint64_t conditional_build_attempts() const { return conditional_build_attempts_; }
    std::uint64_t ancestor_visits() const { return ancestor_visits_; }
    std::size_t maximum_depth() const { return maximum_depth_; }

private:
    Count min_support_;
    const GlobalOrder& order_;
    MFIRepository repository_;
    std::vector<Item> prefix_;

    std::deque<FPTree> tree_pool_;
    std::deque<ConditionalWorkspace> workspace_pool_;
    std::deque<std::vector<Item>> mapping_pool_;
    std::deque<std::vector<std::pair<Item, Count>>> path_pool_;

    std::uint64_t recursive_calls_{0};
    std::uint64_t conditional_trees_{0};
    std::uint64_t conditional_build_attempts_{0};
    std::uint64_t ancestor_visits_{0};
    std::size_t maximum_depth_{0};

    void ensure_depth(std::size_t depth) {
        while (tree_pool_.size() <= depth) tree_pool_.emplace_back();
        while (workspace_pool_.size() <= depth) workspace_pool_.emplace_back();
        while (mapping_pool_.size() <= depth) mapping_pool_.emplace_back();
        while (path_pool_.size() <= depth) path_pool_.emplace_back();
    }

    void mine_tree(const FPTree& tree,
                   const std::vector<Item>& local_to_original,
                   std::size_t depth) {
        ++recursive_calls_;
        maximum_depth_ = std::max(maximum_depth_, depth);
        ensure_depth(depth + 1);

        if (tree.empty()) {
            if (!prefix_.empty()) repository_.add(prefix_, 0);
            return;
        }

        if (tree.is_single_path()) {
            auto& path = path_pool_[depth];
            tree.extract_single_path(path);
            const std::size_t old_size = prefix_.size();
            prefix_.reserve(old_size + path.size());
            Count support = std::numeric_limits<Count>::max();
            for (const auto& entry : path) {
                prefix_.push_back(local_to_original[entry.first]);
                support = std::min(support, entry.second);
            }
            repository_.add(prefix_, support);
            prefix_.resize(old_size);
            return;
        }

        for (std::size_t idx = tree.header().size(); idx-- > 0;) {
            const HeaderEntry& header = tree.header()[idx];
            if (header.support < min_support_) continue;

            prefix_.push_back(local_to_original[idx]);

            FPTree& conditional_tree = tree_pool_[depth + 1];
            ConditionalWorkspace& workspace = workspace_pool_[depth + 1];
            std::vector<Item>& local_to_parent = mapping_pool_[depth + 1];

            ++conditional_build_attempts_;
            const bool built = build_conditional_tree_direct(
                tree, static_cast<Item>(idx), min_support_, conditional_tree,
                local_to_parent, workspace, ancestor_visits_);

            if (!built) {
                repository_.add(prefix_, header.support);
                prefix_.pop_back();
                continue;
            }

            ++conditional_trees_;
            std::vector<Item>& child_to_original = mapping_pool_[depth];
            child_to_original.clear();
            child_to_original.reserve(local_to_parent.size());
            for (Item parent_local : local_to_parent)
                child_to_original.push_back(local_to_original[parent_local]);

            mine_tree(conditional_tree, child_to_original, depth + 1);
            prefix_.pop_back();
        }
    }
};

static Count parse_min_support(const std::string& argument,
                               Count transactions,
                               double& relative_out) {
    char* end = nullptr;
    const double value = std::strtod(argument.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(value) || value <= 0.0)
        throw std::runtime_error("Invalid minimum support: " + argument);

    const bool explicitly_relative =
        argument.find('.') != std::string::npos ||
        argument.find('e') != std::string::npos ||
        argument.find('E') != std::string::npos;

    if (explicitly_relative && value <= 1.0) {
        relative_out = value;
        return static_cast<Count>(std::ceil(value * static_cast<double>(transactions)));
    }

    if (std::floor(value) != value)
        throw std::runtime_error("Absolute minimum support must be an integer");

    relative_out = value / static_cast<double>(transactions);
    return static_cast<Count>(value);
}

static void write_patterns(const std::string& output, const MFIRepository& repository) {
    std::vector<Pattern> patterns = repository.patterns();
    std::sort(patterns.begin(), patterns.end(), [](const Pattern& a, const Pattern& b) {
        return a.items.size() != b.items.size() ? a.items.size() < b.items.size()
                                                : a.items < b.items;
    });

    std::ofstream stream(output);
    if (!stream) throw std::runtime_error("Cannot create output file: " + output);
    for (const Pattern& pattern : patterns) {
        for (std::size_t i = 0; i < pattern.items.size(); ++i) {
            if (i) stream << ' ';
            stream << pattern.items[i];
        }
        stream << " (" << pattern.support << ")\n";
    }
}

template <typename TimePoint>
static double elapsed_seconds(const TimePoint& start, const TimePoint& end) {
    return std::chrono::duration<double>(end - start).count();
}

int main(int argc, char** argv) {
    try {
        if (argc != 4) {
            std::cerr << "Usage: " << argv[0] << " DATASET MIN_SUPPORT OUTPUT\n";
            return EXIT_FAILURE;
        }

        const std::string input = argv[1];
        const std::string min_argument = argv[2];
        const std::string output = argv[3];

        const auto total_start = std::chrono::steady_clock::now();
        MappedFile file(input);

        const auto pass1_start = std::chrono::steady_clock::now();
        DatabaseInfo info = first_pass(file);
        const auto pass1_end = std::chrono::steady_clock::now();
        if (info.transactions == 0) throw std::runtime_error("No transactions found");

        double relative_support = 0.0;
        const Count min_support = parse_min_support(
            min_argument, info.transactions, relative_support);
        if (min_support == 0 || min_support > info.transactions)
            throw std::runtime_error("Minimum support is outside valid range");

        GlobalOrder order = build_global_order(info, min_support);

        const auto tree_start = std::chrono::steady_clock::now();
        FPTree tree = build_initial_tree(file, order, info.transactions);
        const auto tree_end = std::chrono::steady_clock::now();
        std::cerr << "FP-tree completed: nodes=" << tree.node_count() << std::endl;

        const auto mining_start = std::chrono::steady_clock::now();
        Miner miner(min_support, order);
        miner.mine(tree);
        const auto mining_end = std::chrono::steady_clock::now();

        write_patterns(output, miner.repository());
        const auto total_end = std::chrono::steady_clock::now();

        std::cout << "Transactions processed: " << info.transactions << '\n';
        std::cout << "Distinct items: " << info.distinct_items << '\n';
        std::cout << "Maximum item identifier: " << info.max_item << '\n';
        std::cout << "Frequent 1-items: " << order.rank_to_original.size() << '\n';
        std::cout << "Relative min support: " << relative_support << '\n';
        std::cout << "Absolute min support: " << min_support << '\n';
        std::cout << "FP-tree nodes: " << tree.node_count() << '\n';
        std::cout << "Total of Maximals: " << miner.repository().patterns().size() << '\n';
        std::cout << "Recursive mining calls: " << miner.recursive_calls() << '\n';
        std::cout << "Conditional build attempts: " << miner.conditional_build_attempts() << '\n';
        std::cout << "Conditional trees built: " << miner.conditional_trees() << '\n';
        std::cout << "Conditional ancestor visits: " << miner.ancestor_visits() << '\n';
        std::cout << "Maximum recursion depth: " << miner.maximum_depth() << '\n';
        std::cout << "First pass time: " << elapsed_seconds(pass1_start, pass1_end) << " s\n";
        std::cout << "FP-tree construction time: " << elapsed_seconds(tree_start, tree_end) << " s\n";
        std::cout << "Mining time: " << elapsed_seconds(mining_start, mining_end) << " s\n";
        std::cout << "Total end-to-end time: " << elapsed_seconds(total_start, total_end) << " s\n";
        std::cout << "Output: " << output << '\n';
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
