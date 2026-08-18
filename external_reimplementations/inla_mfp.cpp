#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using Clock = std::chrono::steady_clock;

struct PPCode { uint32_t pre, post, count; };
using NList = std::vector<PPCode>;

// 24 bytes/node instead of 28+: parent is unnecessary after insertion.
struct Node {
    int32_t item = -1;
    int32_t firstChild = -1;
    int32_t nextSibling = -1;
    uint32_t count = 0;
    uint32_t pre = 0;
    uint32_t post = 0;
    Node() = default;
    explicit Node(int32_t i) : item(i) {}
};
static_assert(sizeof(Node) == 24, "Unexpected Node size");

struct Candidate {
    std::vector<int> items;
    NList nl;
    uint32_t support = 0;
};

static std::vector<int> unionSorted(const std::vector<int>& a, const std::vector<int>& b) {
    std::vector<int> r;
    r.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(r));
    return r;
}

class MappedFile {
public:
    explicit MappedFile(const std::string& path) {
#ifdef _WIN32
        file_ = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open input file: " + path);
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(file_, &sz) || sz.QuadPart <= 0) {
            CloseHandle(file_); file_ = INVALID_HANDLE_VALUE;
            throw std::runtime_error("Cannot determine input file size: " + path);
        }
        size_ = static_cast<size_t>(sz.QuadPart);
        mapping_ = CreateFileMappingA(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping_) {
            CloseHandle(file_); file_ = INVALID_HANDLE_VALUE;
            throw std::runtime_error("CreateFileMapping failed for: " + path);
        }
        data_ = static_cast<const char*>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
        if (!data_) {
            CloseHandle(mapping_); mapping_ = nullptr;
            CloseHandle(file_); file_ = INVALID_HANDLE_VALUE;
            throw std::runtime_error("MapViewOfFile failed for: " + path);
        }
#else
        fd_ = open(path.c_str(), O_RDONLY);
        if (fd_ < 0) throw std::runtime_error("Cannot open input file: " + path);
        struct stat st{};
        if (fstat(fd_, &st) != 0 || st.st_size <= 0) {
            close(fd_); fd_ = -1;
            throw std::runtime_error("Cannot determine input file size: " + path);
        }
        size_ = static_cast<size_t>(st.st_size);
        void* p = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0);
        if (p == MAP_FAILED) {
            close(fd_); fd_ = -1;
            throw std::runtime_error("mmap failed for: " + path);
        }
        data_ = static_cast<const char*>(p);
#ifdef MADV_SEQUENTIAL
        madvise(const_cast<char*>(data_), size_, MADV_SEQUENTIAL);
#endif
#endif
    }

    ~MappedFile() {
#ifdef _WIN32
        if (data_) UnmapViewOfFile(data_);
        if (mapping_) CloseHandle(mapping_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
        if (data_) munmap(const_cast<char*>(data_), size_);
        if (fd_ >= 0) close(fd_);
#endif
    }

    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;
    const char* data() const { return data_; }
    size_t size() const { return size_; }

private:
    const char* data_ = nullptr;
    size_t size_ = 0;
#ifdef _WIN32
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE mapping_ = nullptr;
#else
    int fd_ = -1;
#endif
};

class MaximalStore {
public:
    bool coveredByKnownMaximal(const std::vector<int>& x) const {
        for (const auto& m : maximals_) {
            if (m.size() >= x.size() && std::includes(m.begin(), m.end(), x.begin(), x.end())) return true;
        }
        return false;
    }

    void insert(std::vector<int> x) {
        std::sort(x.begin(), x.end());
        x.erase(std::unique(x.begin(), x.end()), x.end());
        if (coveredByKnownMaximal(x)) return;
        size_t w = 0;
        for (size_t i = 0; i < maximals_.size(); ++i) {
            const auto& m = maximals_[i];
            const bool oldIsSubset = m.size() <= x.size() && std::includes(x.begin(), x.end(), m.begin(), m.end());
            if (!oldIsSubset) {
                if (w != i) maximals_[w] = std::move(maximals_[i]);
                ++w;
            }
        }
        maximals_.resize(w);
        maximals_.push_back(std::move(x));
    }

    const std::vector<std::vector<int>>& data() const { return maximals_; }
private:
    std::vector<std::vector<int>> maximals_;
};

class INLAMFP {
public:
    INLAMFP(std::string input, double minsup, std::string output)
        : input_(std::move(input)), minSupRel_(minsup), output_(std::move(output)), mapped_(input_) {}

    void run() {
        const auto t0 = Clock::now();
        firstPass();
        const auto t1 = Clock::now();
        std::cerr << "First pass completed: transactions=" << nTransactions_
                  << ", frequent-1=" << denseToOriginal_.size() << std::endl;

        buildPPCTree();
        const auto t2 = Clock::now();
        std::cerr << "PPC-tree completed: nodes=" << ppcNodeCount_ << std::endl;

        buildNLists();
        const auto t3 = Clock::now();
        std::cerr << "N-lists completed; mining started" << std::endl;

        mine();
        const auto t4 = Clock::now();
        std::cerr << "Mining completed: maximals=" << maximals_.data().size()
                  << ", DFS nodes=" << dfsNodes_ << std::endl;

        writeOutput();
        const auto t5 = Clock::now();

        auto secs = [](auto a, auto b) { return std::chrono::duration<double>(b-a).count(); };
        std::cout << "Transactions processed: " << nTransactions_ << '\n';
        std::cout << "Distinct items: " << distinctItems_ << '\n';
        std::cout << "Frequent 1-items: " << denseToOriginal_.size() << '\n';
        std::cout << "Relative min support: " << minSupRel_ << '\n';
        std::cout << "Absolute min support: " << minSupAbs_ << '\n';
        std::cout << "PPC-tree nodes: " << ppcNodeCount_ << '\n';
        std::cout << "Total of Maximals: " << maximals_.data().size() << '\n';
        std::cout << "DFS nodes visited: " << dfsNodes_ << '\n';
        std::cout << "N-list intersections: " << intersections_ << '\n';
        std::cout << "Equivalence absorptions: " << equivalenceAbsorptions_ << '\n';
        std::cout << "Shared-prefix items reused: " << reusedPrefixItems_ << '\n';
        std::cout << "First pass time: " << secs(t0,t1) << " s\n";
        std::cout << "PPC-tree construction time: " << secs(t1,t2) << " s\n";
        std::cout << "N-list construction time: " << secs(t2,t3) << " s\n";
        std::cout << "Mining time: " << secs(t3,t4) << " s\n";
        std::cout << "Output time: " << secs(t4,t5) << " s\n";
        std::cout << "Total end-to-end time: " << secs(t0,t5) << " s\n";
        std::cout << "Output: " << output_ << '\n';
    }

private:
    std::string input_, output_;
    double minSupRel_;
    MappedFile mapped_;
    uint64_t nTransactions_ = 0;
    uint64_t distinctItems_ = 0;
    uint32_t minSupAbs_ = 0;
    size_t ppcNodeCount_ = 0;
    uint64_t dfsNodes_ = 0, intersections_ = 0, equivalenceAbsorptions_ = 0;
    uint64_t reusedPrefixItems_ = 0;

    std::vector<int> denseToOriginal_;
    std::vector<int32_t> originalToDense_;
    std::vector<uint32_t> denseSupport_;
    std::vector<Node> nodes_;
    std::vector<NList> singletonNLists_;
    MaximalStore maximals_;

    // FIM benchmark files are sets: an item occurs at most once per transaction.
    // This avoids sorting/deduplicating every transaction in the counting pass.
    static constexpr bool kInputTransactionsContainUniqueItems = true;

    template<class Fn>
    void scanTransactions(Fn&& fn) const {
        const char* p = mapped_.data();
        const char* const end = p + mapped_.size();
        std::vector<int> tx;
        tx.reserve(128);

        while (p < end) {
            tx.clear();
            while (p < end && (*p == '\n' || *p == '\r')) ++p;
            if (p >= end) break;

            while (p < end && *p != '\n') {
                while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
                if (p >= end || *p == '\n') break;
                if (*p == '-') throw std::runtime_error("Negative item identifiers are not supported");
                uint32_t value = 0;
                bool got = false;
                while (p < end) {
                    const unsigned char c = static_cast<unsigned char>(*p);
                    if (c < '0' || c > '9') break;
                    got = true;
                    value = value * 10u + static_cast<uint32_t>(c - '0');
                    ++p;
                }
                if (got) tx.push_back(static_cast<int>(value));
                else ++p; // tolerate an unexpected separator
            }
            if (p < end && *p == '\n') ++p;
            if (!tx.empty()) fn(tx);
        }
    }

    void firstPass() {
        std::vector<uint32_t> counts(1024, 0);
        scanTransactions([&](std::vector<int>& tx) {
            ++nTransactions_;
            if (!kInputTransactionsContainUniqueItems) {
                std::sort(tx.begin(), tx.end());
                tx.erase(std::unique(tx.begin(), tx.end()), tx.end());
            }
            for (int x : tx) {
                const size_t id = static_cast<size_t>(x);
                if (id >= counts.size()) {
                    size_t newSize = counts.size();
                    while (newSize <= id) newSize = std::max(newSize * 2, id + 1);
                    counts.resize(newSize, 0);
                }
                if (counts[id]++ == 0) ++distinctItems_;
            }
        });

        if (!nTransactions_) throw std::runtime_error("Dataset contains no transactions");
        minSupAbs_ = static_cast<uint32_t>(std::ceil(minSupRel_ * static_cast<double>(nTransactions_) - 1e-12));

        std::vector<std::pair<int,uint32_t>> freq;
        freq.reserve(static_cast<size_t>(distinctItems_));
        for (size_t id = 0; id < counts.size(); ++id)
            if (counts[id] >= minSupAbs_) freq.emplace_back(static_cast<int>(id), counts[id]);

        std::sort(freq.begin(), freq.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });

        denseToOriginal_.reserve(freq.size());
        denseSupport_.reserve(freq.size());
        originalToDense_.assign(counts.size(), -1);
        for (size_t i = 0; i < freq.size(); ++i) {
            denseToOriginal_.push_back(freq[i].first);
            denseSupport_.push_back(freq[i].second);
            originalToDense_[static_cast<size_t>(freq[i].first)] = static_cast<int32_t>(i);
        }
        std::vector<uint32_t>().swap(counts);
    }

    // Move-to-front sibling lookup: frequently reused branches become O(1)-ish.
    int findChildMoveToFront(int parent, int item) {
        int prev = -1;
        int child = nodes_[parent].firstChild;
        while (child != -1) {
            if (nodes_[child].item == item) {
                if (prev != -1) {
                    nodes_[prev].nextSibling = nodes_[child].nextSibling;
                    nodes_[child].nextSibling = nodes_[parent].firstChild;
                    nodes_[parent].firstChild = child;
                }
                return child;
            }
            prev = child;
            child = nodes_[child].nextSibling;
        }
        return -1;
    }

    static void sortAndUniqueSmall(std::vector<int>& v) {
        // Insertion sort wins for the short filtered transactions common here.
        for (size_t i = 1; i < v.size(); ++i) {
            int x = v[i];
            size_t j = i;
            while (j > 0 && v[j-1] > x) { v[j] = v[j-1]; --j; }
            v[j] = x;
        }
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }

    void buildPPCTree() {
        nodes_.clear();
        const uint64_t estimatedNodes = std::max<uint64_t>(
            nTransactions_ + 1,
            std::min<uint64_t>(12'000'000ULL, nTransactions_ * 7ULL + 1ULL));
        nodes_.reserve(static_cast<size_t>(estimatedNodes));
        nodes_.emplace_back(-1);
        nodes_[0].count = static_cast<uint32_t>(std::min<uint64_t>(nTransactions_, UINT32_MAX));

        std::vector<int> rootChild(denseToOriginal_.size(), -1);
        std::vector<int> previousItems, previousPath;
        previousItems.reserve(128);
        previousPath.reserve(128);

        scanTransactions([&](std::vector<int>& tx) {
            std::vector<int> dense;
            dense.reserve(tx.size());
            for (int x : tx) {
                const size_t id = static_cast<size_t>(x);
                if (id < originalToDense_.size()) {
                    const int32_t d = originalToDense_[id];
                    if (d >= 0) dense.push_back(static_cast<int>(d));
                }
            }
            if (dense.empty()) return;
            sortAndUniqueSmall(dense);

            size_t lcp = 0;
            const size_t commonLimit = std::min(dense.size(), previousItems.size());
            while (lcp < commonLimit && dense[lcp] == previousItems[lcp]) ++lcp;

            std::vector<int> currentPath;
            currentPath.reserve(dense.size());
            int parent = 0;
            for (size_t k = 0; k < lcp; ++k) {
                const int idx = previousPath[k];
                ++nodes_[idx].count;
                currentPath.push_back(idx);
                parent = idx;
            }
            reusedPrefixItems_ += lcp;

            for (size_t k = lcp; k < dense.size(); ++k) {
                const int item = dense[k];
                int idx;
                if (parent == 0) {
                    idx = rootChild[static_cast<size_t>(item)];
                } else {
                    idx = findChildMoveToFront(parent, item);
                }

                if (idx == -1) {
                    idx = static_cast<int>(nodes_.size());
                    nodes_.emplace_back(item);
                    nodes_.back().count = 1;
                    nodes_.back().nextSibling = nodes_[parent].firstChild;
                    nodes_[parent].firstChild = idx;
                    if (parent == 0) rootChild[static_cast<size_t>(item)] = idx;
                } else {
                    ++nodes_[idx].count;
                }
                currentPath.push_back(idx);
                parent = idx;
            }

            previousItems.swap(dense);
            previousPath.swap(currentPath);
        });

        uint32_t pre = 0, post = 0;
        struct Frame { int node, child; bool entered; };
        std::vector<Frame> stack;
        stack.reserve(256);
        stack.push_back({0, nodes_[0].firstChild, false});
        while (!stack.empty()) {
            auto& f = stack.back();
            if (!f.entered) { nodes_[f.node].pre = pre++; f.entered = true; }
            if (f.child != -1) {
                const int c = f.child;
                f.child = nodes_[c].nextSibling;
                stack.push_back({c, nodes_[c].firstChild, false});
            } else {
                nodes_[f.node].post = post++;
                stack.pop_back();
            }
        }
        ppcNodeCount_ = nodes_.size();
    }

    void buildNLists() {
        singletonNLists_.assign(denseToOriginal_.size(), {});
        std::vector<size_t> counts(denseToOriginal_.size(), 0);
        for (size_t i = 1; i < nodes_.size(); ++i) ++counts[static_cast<size_t>(nodes_[i].item)];
        for (size_t i = 0; i < counts.size(); ++i) singletonNLists_[i].reserve(counts[i]);
        for (size_t i = 1; i < nodes_.size(); ++i) {
            const auto& n = nodes_[i];
            singletonNLists_[static_cast<size_t>(n.item)].push_back({n.pre, n.post, n.count});
        }
        for (auto& nl : singletonNLists_) {
            std::sort(nl.begin(), nl.end(), [](const PPCode& a, const PPCode& b) { return a.pre < b.pre; });
        }
        std::vector<Node>().swap(nodes_);
    }

    static NList intersectLinear(const NList& a, const NList& b, uint32_t& support, bool& bSubsetA) {
        NList out;
        out.reserve(std::min(a.size(), b.size()));
        support = 0;
        bSubsetA = true;
        size_t ia = 0;
        for (const auto& cb : b) {
            while (ia < a.size() && !(a[ia].pre < cb.pre && a[ia].post > cb.post)) {
                if (a[ia].pre >= cb.pre) break;
                ++ia;
            }
            if (ia == a.size() || !(a[ia].pre < cb.pre && a[ia].post > cb.post)) {
                bSubsetA = false;
                continue;
            }
            if (!out.empty() && out.back().pre == a[ia].pre) out.back().count += cb.count;
            else out.push_back({a[ia].pre, a[ia].post, cb.count});
            support += cb.count;
        }
        return out;
    }

    void mine() {
        std::vector<Candidate> root;
        root.reserve(denseToOriginal_.size());
        for (int i = static_cast<int>(denseToOriginal_.size()) - 1; i >= 0; --i) {
            Candidate c;
            c.items = {i};
            c.nl = std::move(singletonNLists_[static_cast<size_t>(i)]);
            c.support = denseSupport_[static_cast<size_t>(i)];
            root.push_back(std::move(c));
        }
        std::vector<int> empty;
        dfs(root, empty);
        std::vector<NList>().swap(singletonNLists_);
    }

    void dfs(const std::vector<Candidate>& cand, const std::vector<int>& prefix) {
        ++dfsNodes_;
        if ((dfsNodes_ & ((1u << 20) - 1)) == 0) {
            std::cerr << "DFS nodes=" << dfsNodes_ << ", maximals=" << maximals_.data().size()
                      << ", intersections=" << intersections_ << std::endl;
        }

        std::vector<std::vector<int>> suffix(cand.size() + 1);
        for (size_t k = cand.size(); k-- > 0;) suffix[k] = unionSorted(cand[k].items, suffix[k+1]);

        for (size_t i = 0; i < cand.size(); ++i) {
            std::vector<int> closure = cand[i].items;
            std::vector<Candidate> next;
            next.reserve(cand.size() - i - 1);

            for (size_t j = i + 1; j < cand.size(); ++j) {
                uint32_t sup = 0;
                bool baseSubsetCandidate = false;
                ++intersections_;
                NList nl = intersectLinear(cand[j].nl, cand[i].nl, sup, baseSubsetCandidate);
                if (sup < minSupAbs_) continue;

                if (sup == cand[i].support) {
                    closure = unionSorted(closure, cand[j].items);
                    ++equivalenceAbsorptions_;
                    continue;
                }
                Candidate child;
                child.items = cand[j].items;
                child.nl = std::move(nl);
                child.support = sup;
                next.push_back(std::move(child));
            }

            std::vector<int> baseItems = unionSorted(prefix, closure);
            std::vector<int> lookahead = unionSorted(baseItems, suffix[i+1]);
            if (maximals_.coveredByKnownMaximal(lookahead)) continue;

            if (next.empty()) maximals_.insert(std::move(baseItems));
            else dfs(next, baseItems);
        }
    }

    void writeOutput() {
        std::ofstream out(output_, std::ios::binary);
        if (!out) throw std::runtime_error("Cannot create output file: " + output_);
        std::vector<std::vector<int>> rows;
        rows.reserve(maximals_.data().size());
        for (const auto& m : maximals_.data()) {
            std::vector<int> r;
            r.reserve(m.size());
            for (int d : m) r.push_back(denseToOriginal_[static_cast<size_t>(d)]);
            std::sort(r.begin(), r.end());
            rows.push_back(std::move(r));
        }
        std::sort(rows.begin(), rows.end());
        for (const auto& r : rows) {
            for (size_t i = 0; i < r.size(); ++i) {
                if (i) out << ' ';
                out << r[i];
            }
            out << '\n';
        }
    }
};

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: " << argv[0] << " <dataset> <relative_min_support> <output>\n";
        return 1;
    }
    try {
        const double minsup = std::stod(argv[2]);
        if (!(minsup > 0.0 && minsup <= 1.0))
            throw std::runtime_error("relative_min_support must be in (0,1]");
        INLAMFP(argv[1], minsup, argv[3]).run();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 2;
    }
}
