/*
 ============================================================================
 Name        : MaximalesDFS.c
 Author      : Reyder Cruz de la Osa
 Version     : 1.0
 Copyright   : Your copyright notice
 Description : Hello World in C, Ansi-style
 ============================================================================
 */

/*
 * Hybrid long-MFI and binary-cache revision (v10)
 * --------------------------------
 * DFS depth and stored pattern length are dynamically sized from the number
 * of frequent singleton items.  Full subset-hash expansion is applied only
 * to MFIs of length <= INDEX_SUBSET_LIMIT.  Longer MFIs remain in the normal
 * per-length collection and are checked by an exact overflow scan during
 * backward maximality testing.  Therefore, long patterns do not trigger
 * 2^|M| index construction and are never silently omitted.
 */

#pragma GCC target("sse4.2")
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <inttypes.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <nmmintrin.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define INDEX_SUBSET_LIMIT 15U        // Default full-indexing cutoff (override with --index-limit N).
#define MAX_INDEX_SUBSET_LIMIT 24U    // Upper bound accepted for --index-limit.
#ifndef MFICT_TIMERS
#define MFICT_TIMERS 0                // 1: time every query/insertion (adds clock calls to the hot path).
#endif
#define MAX_UNIQUE_ITEMS 6000000	    		// Máxima cantidad de ítems, por defecto.
#define MAX_TRANSACTIONS 2000000			// Máxima cantidad de transacciones, por defecto.
#define DEFAULT_HASH_TABLE_SIZE 1000000U // Default subset-hash bucket count (m).
#define HASH_MULTIPLIER 19U              // Polynomial-hash multiplier (a).



// Definición de la estructura Itemset
/* A stored MFI.  Its items are kept as frequent-item ranks (0-based, in
 * search order) in the shared arena mfi_rank_arena[offset .. offset+size). */
typedef struct {
    uint64_t offset;
    unsigned int sup;
    uint32_t size;
} Itemset;

/* MFIs grouped by length; entries are MFI identifiers (indexes into mfi_store). */
typedef struct {
    uint32_t* ids;
    unsigned int count;
    unsigned int capacity;
} MaximalList;

/* One subset-hash bucket: MFI identifiers in insertion order.
 * The bucket is nonempty iff sets_count > 0. */
typedef struct {
    uint32_t* sets;
    unsigned int sets_count;
    unsigned int capacity;
} Bloom;

// Definición de la estructura Matriz Binaria
typedef struct
{
   unsigned int* bti_data;
   unsigned int** bti;
   unsigned int btiCountRow;
   unsigned int btiCountColumns;
   char btiItemsCountLastRow;
} Bti;

// Definición de la estructura UnoFrecuentes
typedef struct
{
	unsigned int* items;
	unsigned int items_count;
	unsigned int* items_support;
	unsigned int* map1_N;
} UnoFrecuentes;

// Definición de la estructura Block
typedef struct
{
   unsigned int value;
   unsigned int number;
} Block;



typedef struct {
    Block* blocks;
    unsigned int count;
} BlockList;



UnoFrecuentes* uno_frecuentes;
MaximalList* maximal_list;
Itemset* mfi_store;                 /* all stored MFIs, by identifier */
uint32_t mfi_store_count;
uint32_t mfi_store_capacity;
uint32_t* mfi_rank_arena;           /* concatenated rank arrays of stored MFIs */
uint64_t mfi_rank_arena_used;
uint64_t mfi_rank_arena_capacity;
uint64_t mfis_stored_total;         /* sum of maximal_list[*].count */
unsigned int index_subset_limit = INDEX_SUBSET_LIMIT;
static unsigned int* subset_hash_scratch; /* h(mask) for the subsets of one MFI */
unsigned int maximal_list_count;
Bloom* bloom;
unsigned int transactions_count;
unsigned int absolute_min_support;
unsigned int processed_unique_items;
unsigned int maximum_item_identifier;
unsigned int total_maximals_found;
unsigned int hash_table_size = DEFAULT_HASH_TABLE_SIZE;
double input_parsing_seconds;
double frequent_item_setup_seconds;
double vertical_matrix_seconds;
static const char* transaction_cache_path = NULL;
static int transaction_cache_hit = 0;

#define CACHE_VERSION 1U
typedef struct {
    char magic[8];
    uint32_t version;
    uint32_t header_size;
    uint64_t source_size;
    int64_t source_mtime;
    uint32_t transactions;
    uint32_t max_item;
    uint32_t unique_items;
    uint32_t max_support;
    uint64_t support_offset;
} TransactionCacheHeader;

/* Advance without relying on fseeko/_fseeki64.  This keeps the cache format
 * usable with older Windows GCC runtimes and with files larger than 2 GiB. */
static int cache_discard_bytes(FILE* file, uint64_t byte_count) {
    unsigned char discard_buffer[64U * 1024U];
    while (byte_count) {
        size_t chunk = byte_count > sizeof(discard_buffer)
            ? sizeof(discard_buffer) : (size_t)byte_count;
        if (fread(discard_buffer, 1, chunk, file) != chunk) return 0;
        byte_count -= chunk;
    }
    return 1;
}

static int source_identity(const char* path, uint64_t* size, int64_t* mtime) {
    struct stat info;
    if (stat(path, &info) != 0) return 0;
    *size = (uint64_t)info.st_size;
    *mtime = (int64_t)info.st_mtime;
    return 1;
}

static int cache_header_valid(const TransactionCacheHeader* header,
                              const char* source_path) {
    uint64_t size;
    int64_t mtime;
    if (memcmp(header->magic, "MFICTB10", 8) != 0 ||
        header->version != CACHE_VERSION ||
        header->header_size != sizeof(TransactionCacheHeader) ||
        !source_identity(source_path, &size, &mtime)) return 0;
    return header->source_size == size && header->source_mtime == mtime &&
           header->transactions > 0 && header->max_item < MAX_UNIQUE_ITEMS;
}

typedef struct {
    uint64_t queries;
    uint64_t accepted_candidates;
    uint64_t rejected_candidates;
    uint64_t empty_bucket_queries;
    uint64_t nonempty_bucket_queries;
    uint64_t bucket_references_visited;
    uint64_t references_skipped_by_length;
    uint64_t exact_subset_tests;
    uint64_t linear_candidate_pool;
    uint64_t indexed_references;
    uint64_t allocated_reference_slots;
    uint64_t nonempty_buckets;
    uint64_t fully_indexed_mfis;
    uint64_t overflow_mfis;
    uint64_t overflow_queries;
    uint64_t overflow_candidates_visited;
    uint64_t overflow_exact_subset_tests;
    unsigned int max_queried_bucket_size;
    unsigned int max_depth_reached;
    double query_seconds;
    double construction_seconds;
} IndexMetrics;

IndexMetrics index_metrics = {0};

typedef enum {
    MAXIMALITY_INDEXED,
    MAXIMALITY_LINEAR
} MaximalityMode;

MaximalityMode maximality_mode = MAXIMALITY_INDEXED;

static void fail_limit(const char* message) {
    fprintf(stderr, "ERROR: %s\n", message);
    exit(EXIT_FAILURE);
}

/* High-resolution elapsed-time clock, portable across Windows and POSIX. */
static double elapsed_clock_seconds(void) {
#ifdef _WIN32
    LARGE_INTEGER counter;
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec timestamp;
    clock_gettime(CLOCK_MONOTONIC, &timestamp);
    return (double)timestamp.tv_sec + (double)timestamp.tv_nsec / 1000000000.0;
#endif
}

static unsigned int support_threshold(long double relative_support,
                                      unsigned int transaction_total) {
    long double product = relative_support * (long double)transaction_total;
    return (unsigned int)ceill(nextafterl(product, -INFINITY));
}

/* Parses one non-negative decimal item identifier. Returns 1 for an item,
 * 0 at end of line, and -1 for malformed or out-of-range input. */
static int next_item_id(char** cursor, unsigned int* item) {
    unsigned char* p = (unsigned char*)*cursor;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p == '\0') {
        *cursor = (char*)p;
        return 0;
    }
    if (*p < '0' || *p > '9') return -1;

    unsigned int value = 0;
    do {
        unsigned int digit = (unsigned int)(*p - '0');
        if (value > (MAX_UNIQUE_ITEMS - 1U - digit) / 10U) return -1;
        value = value * 10U + digit;
        p++;
    } while (*p >= '0' && *p <= '9');

    if (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
        return -1;
    *item = value;
    *cursor = (char*)p;
    return 1;
}

/* Second sequential pass: constructs the vertical bitmap matrix directly
 * from the file after the frequent 1-items are known. */
static void build_vertical_matrix(const char* fileName, Bti* b,
                                  unsigned int* map1_N) {
    FILE* file = fopen(fileName, "r");
    if (!file) {
        perror("Error reopening dataset for the second pass");
        exit(EXIT_FAILURE);
    }
    char* buffer = NULL;
    size_t capacity = 0;
    ssize_t length;
    unsigned int transaction = 0;

    while ((length = getline(&buffer, &capacity, file)) != -1) {
        (void)length;
        if (transaction >= transactions_count)
            fail_limit("The dataset changed between the first and second pass.");
        char* cursor = buffer;
        unsigned int item;
        int status;
        while ((status = next_item_id(&cursor, &item)) == 1) {
            unsigned int mapped = map1_N[item];
            if (mapped > 0)
                b->bti[mapped - 1][transaction / 32] |= 1U << (transaction % 32);
        }
        if (status < 0)
            fail_limit("Malformed or out-of-range item identifier in the second pass.");
        transaction++;
    }
    free(buffer);
    fclose(file);
    if (transaction != transactions_count)
        fail_limit("The dataset changed between the first and second pass.");
}

/* Constructs the vertical matrix from cache transaction records.  Each
 * record contains a uint32 item count followed by that many uint32 IDs. */
static void build_vertical_matrix_cache(const char* cacheName, Bti* b,
                                        unsigned int* map1_N) {
    FILE* file = fopen(cacheName, "rb");
    if (!file) fail_limit("Cannot open the transaction cache.");
    setvbuf(file, NULL, _IOFBF, 8U * 1024U * 1024U);
    TransactionCacheHeader header;
    if (fread(&header, sizeof(header), 1, file) != 1 ||
        memcmp(header.magic, "MFICTB10", 8) != 0)
        fail_limit("Malformed transaction-cache header.");
    uint32_t* items = NULL;
    size_t capacity = 0;
    for (uint32_t transaction = 0; transaction < header.transactions; transaction++) {
        uint32_t count;
        if (fread(&count, sizeof(count), 1, file) != 1)
            fail_limit("Truncated transaction cache.");
        if (count > capacity) {
            uint32_t* grown = (uint32_t*)realloc(items, (size_t)count * sizeof(uint32_t));
            if (!grown) fail_limit("Memory allocation failed while reading the cache.");
            items = grown;
            capacity = count;
        }
        if (count && fread(items, sizeof(uint32_t), count, file) != count)
            fail_limit("Truncated transaction cache.");
        for (uint32_t j = 0; j < count; j++) {
            uint32_t mapped = map1_N[items[j]];
            if (mapped > 0)
                b->bti[mapped - 1][transaction / 32] |= 1U << (transaction % 32);
        }
    }
    free(items);
    fclose(file);
}

// Lee el conjunto de datos desde un fichero de nombre "fileName".
// Primera pasada: cuenta soportes sin conservar las transacciones en RAM.
static unsigned int* v3_last_tx = NULL; static unsigned int v3_last_tx_cap = 0;
void read_transactions(const char* fileName, long double min_support, Bti* b) {
    double input_start = elapsed_clock_seconds();
    FILE* file = NULL;
    FILE* cache_file = NULL;
    uint64_t cache_bytes_written = 0;
    TransactionCacheHeader cache_header = {0};
    unsigned int unique_item_count = 0;
    unsigned int unique_items_capacity = 1024;
    unsigned int item_id_capacity = 1024;
    unsigned int* unique_items = (unsigned int*) malloc(
        unique_items_capacity * sizeof(unsigned int));
    unsigned int* unique_supports = (unsigned int*) calloc(
        item_id_capacity, sizeof(unsigned int));
    unsigned char* unique_check = (unsigned char*) calloc(
        item_id_capacity, sizeof(unsigned char));

    if (!unique_items || !unique_supports || !unique_check) {
        fprintf(stderr, "Error: memoria insuficiente para las estructuras de ítems.\n");
        if (file) fclose(file);
        exit(EXIT_FAILURE);
    }

    char* buffer = NULL;
    size_t buffer_capacity = 0;
    ssize_t line_length;
    unsigned int max_item = 0;
    unsigned int max_support = 0;
    unsigned int* transaction_items = NULL;
    size_t transaction_items_capacity = 0;

    transactions_count = 0;

    if (transaction_cache_path) {
        cache_file = fopen(transaction_cache_path, "rb");
        if (cache_file &&
            fread(&cache_header, sizeof(cache_header), 1, cache_file) == 1 &&
            cache_header_valid(&cache_header, fileName)) {
            transaction_cache_hit = 1;
            transactions_count = cache_header.transactions;
            unique_item_count = cache_header.unique_items;
            max_item = cache_header.max_item;
            max_support = cache_header.max_support;
            item_id_capacity = max_item + 1U;
            unique_items_capacity = unique_item_count ? unique_item_count : 1U;
            free(unique_items);
            free(unique_supports);
            free(unique_check);
            unique_items = (unsigned int*)malloc(
                (size_t)unique_items_capacity * sizeof(unsigned int));
            unique_supports = (unsigned int*)calloc(
                (size_t)item_id_capacity, sizeof(unsigned int));
            unique_check = (unsigned char*)calloc(
                (size_t)item_id_capacity, sizeof(unsigned char));
            if (!unique_items || !unique_supports || !unique_check)
                fail_limit("Memory allocation failed while loading cache supports.");
            if (cache_header.support_offset < sizeof(TransactionCacheHeader) ||
                !cache_discard_bytes(
                    cache_file,
                    cache_header.support_offset - sizeof(TransactionCacheHeader)) ||
                fread(unique_supports, sizeof(unsigned int), item_id_capacity,
                      cache_file) != item_id_capacity)
                fail_limit("Truncated cache support table.");
            unsigned int position = 0;
            for (unsigned int item = 0; item <= max_item; item++) {
                if (unique_supports[item]) {
                    unique_items[position++] = item;
                    unique_check[item] = 1;
                }
            }
            if (position != unique_item_count)
                fail_limit("Inconsistent cache support table.");
            fclose(cache_file);
            cache_file = NULL;
        } else {
            if (cache_file) fclose(cache_file);
            cache_file = NULL;
        }
    }

    if (!transaction_cache_hit) {
        file = fopen(fileName, "rb");
        if (!file) {
            perror("Error opening dataset");
            exit(EXIT_FAILURE);
        }
        setvbuf(file, NULL, _IOFBF, 8U * 1024U * 1024U);
        if (transaction_cache_path) {
            cache_file = fopen(transaction_cache_path, "wb+");
            if (!cache_file) fail_limit("Cannot create the transaction cache.");
            setvbuf(cache_file, NULL, _IOFBF, 8U * 1024U * 1024U);
            memcpy(cache_header.magic, "MFICTB10", 8);
            cache_header.version = CACHE_VERSION;
            cache_header.header_size = sizeof(TransactionCacheHeader);
            if (!source_identity(fileName, &cache_header.source_size,
                                 &cache_header.source_mtime))
                fail_limit("Cannot stat the source dataset.");
            if (fwrite(&cache_header, sizeof(cache_header), 1, cache_file) != 1)
                fail_limit("Cannot initialize the transaction cache.");
            cache_bytes_written = sizeof(cache_header);
        }
    }

    while (!transaction_cache_hit &&
           (line_length = getline(&buffer, &buffer_capacity, file)) != -1) {
		(void)line_length;
        if (transactions_count >= MAX_TRANSACTIONS) {
            fprintf(stderr,
                    "Error: la base contiene más de %u transacciones. "
                    "Aumente MAX_TRANSACTIONS.\n",
                    MAX_TRANSACTIONS);
            free(buffer);
            fclose(file);
            exit(EXIT_FAILURE);
        }
		char* ptr = buffer;
		unsigned int item;
		int parse_status;
		uint32_t transaction_item_count = 0;
		while ((parse_status = next_item_id(&ptr, &item)) == 1) {
			if (cache_file) {
				if (transaction_item_count == transaction_items_capacity) {
					size_t new_capacity = transaction_items_capacity ?
					    transaction_items_capacity * 2U : 128U;
					unsigned int* grown_line = (unsigned int*)realloc(
					    transaction_items, new_capacity * sizeof(unsigned int));
					if (!grown_line) fail_limit("Memory allocation failed while caching a transaction.");
					transaction_items = grown_line;
					transaction_items_capacity = new_capacity;
				}
				transaction_items[transaction_item_count++] = item;
			}

			if (item >= item_id_capacity) {
				unsigned int new_capacity = item_id_capacity;
				while (item >= new_capacity && new_capacity < MAX_UNIQUE_ITEMS) {
					if (new_capacity > MAX_UNIQUE_ITEMS / 2) new_capacity = MAX_UNIQUE_ITEMS;
					else new_capacity *= 2;
				}
				unsigned int* grown_supports = (unsigned int*) realloc(
					unique_supports, (size_t)new_capacity * sizeof(unsigned int));
				unsigned char* grown_check = (unsigned char*) realloc(
					unique_check, (size_t)new_capacity * sizeof(unsigned char));
				if (!grown_supports || !grown_check)
					fail_limit("Memory allocation failed while growing item-ID arrays.");
				memset(grown_supports + item_id_capacity, 0,
				       (size_t)(new_capacity - item_id_capacity) * sizeof(unsigned int));
				memset(grown_check + item_id_capacity, 0,
				       (size_t)(new_capacity - item_id_capacity) * sizeof(unsigned char));
				unique_supports = grown_supports;
				unique_check = grown_check;
				item_id_capacity = new_capacity;
			}

			if (item > max_item) max_item = item;
            if (!unique_check[item]) {
				if (unique_item_count == unique_items_capacity) {
					unsigned int new_capacity = unique_items_capacity * 2;
					unsigned int* grown = (unsigned int*) realloc(
						unique_items, (size_t)new_capacity * sizeof(unsigned int));
					if (!grown) fail_limit("Memory allocation failed while growing the unique-item list.");
					unique_items = grown;
					unique_items_capacity = new_capacity;
				}
                unique_items[unique_item_count++] = item;
                unique_check[item] = 1;
            }
            /* count each item once per transaction (transactions are sets) */
            if (v3_last_tx_cap <= item) { unsigned int nc = item_id_capacity > item ? item_id_capacity : item + 1U; v3_last_tx = (unsigned int*) realloc(v3_last_tx, (size_t)nc*sizeof(unsigned int)); if (!v3_last_tx) fail_limit("oom last_tx"); memset(v3_last_tx + v3_last_tx_cap, 0, (size_t)(nc - v3_last_tx_cap)*sizeof(unsigned int)); v3_last_tx_cap = nc; }
            if (v3_last_tx[item] != transactions_count + 1U) {
                v3_last_tx[item] = transactions_count + 1U;
                unique_supports[item]++;
                if (unique_supports[item] > max_support) {
                    max_support = unique_supports[item];
                }
            }

		}
		if (parse_status < 0) {
			fprintf(stderr, "Error de formato o ítem fuera de rango en la transacción %u.\n",
			        transactions_count + 1);
			free(buffer);
			fclose(file);
			exit(EXIT_FAILURE);
		}
		if (cache_file) {
			if (fwrite(&transaction_item_count, sizeof(transaction_item_count), 1,
			           cache_file) != 1 ||
			    (transaction_item_count &&
			     fwrite(transaction_items, sizeof(unsigned int),
			            transaction_item_count, cache_file) != transaction_item_count))
				fail_limit("Failed while writing the transaction cache.");
			cache_bytes_written += sizeof(transaction_item_count) +
			    (uint64_t)transaction_item_count * sizeof(unsigned int);
		}
		transactions_count++;
    }

    free(buffer);
	free(transaction_items);
    if (file) fclose(file);
	if (cache_file) {
		cache_header.transactions = transactions_count;
		cache_header.max_item = max_item;
		cache_header.unique_items = unique_item_count;
		cache_header.max_support = max_support;
		cache_header.support_offset = cache_bytes_written;
		if (fwrite(unique_supports, sizeof(unsigned int), (size_t)max_item + 1U,
		           cache_file) != (size_t)max_item + 1U ||
		    fflush(cache_file) != 0)
			fail_limit("Cannot finalize transaction cache.");
		rewind(cache_file);
		if (fwrite(&cache_header, sizeof(cache_header), 1, cache_file) != 1)
			fail_limit("Cannot finalize transaction cache.");
		fflush(cache_file);
		fclose(cache_file);
		cache_file = NULL;
	}
	double input_done = elapsed_clock_seconds();

    if (transactions_count == 0) {
        fprintf(stderr, "Error: la base de datos está vacía.\n");
        exit(EXIT_FAILURE);
    }

    const unsigned int min_support_abs =
        support_threshold(min_support, transactions_count);
	absolute_min_support = min_support_abs;

	processed_unique_items = unique_item_count;
	maximum_item_identifier = max_item;

    uno_frecuentes = (UnoFrecuentes*) malloc(sizeof(UnoFrecuentes));
    uno_frecuentes->items =
        (unsigned int*) malloc(unique_item_count * sizeof(unsigned int));
    uno_frecuentes->items_support =
        (unsigned int*) malloc(unique_item_count * sizeof(unsigned int));

    unsigned int** support_inv =
        (unsigned int**) calloc(max_support + 1, sizeof(unsigned int*));
    unsigned int* support_inv_count =
        (unsigned int*) calloc(max_support + 1, sizeof(unsigned int));
    unsigned int* support_inv_size =
        (unsigned int*) calloc(max_support + 1, sizeof(unsigned int));

    if (!uno_frecuentes || !uno_frecuentes->items ||
        !uno_frecuentes->items_support || !support_inv ||
        !support_inv_count || !support_inv_size) {
        fprintf(stderr, "Error: memoria insuficiente al construir los ítems frecuentes.\n");
        exit(EXIT_FAILURE);
    }

    /* buckets are allocated lazily (realloc from NULL) only for supports that occur */

    uno_frecuentes->items_count = 0;

    for (unsigned int i = 0; i < unique_item_count; i++) {
        unsigned int item = unique_items[i];
        unsigned int sup_temp = unique_supports[item];

        if (sup_temp >= min_support_abs) {
            if (support_inv_count[sup_temp] == support_inv_size[sup_temp]) {
                unsigned int new_size = support_inv_size[sup_temp] + 100;
                unsigned int* grown = (unsigned int*) realloc(
                    support_inv[sup_temp], new_size * sizeof(unsigned int));
                if (!grown) {
                    fprintf(stderr,
                            "Error: memoria insuficiente al ampliar support_inv[%u].\n",
                            sup_temp);
                    exit(EXIT_FAILURE);
                }
                support_inv[sup_temp] = grown;
                support_inv_size[sup_temp] = new_size;
            }
            support_inv[sup_temp][support_inv_count[sup_temp]++] = item;
        }
    }

    uno_frecuentes->map1_N =
        (unsigned int*) calloc((size_t) max_item + 1, sizeof(unsigned int));
    if (!uno_frecuentes->map1_N) {
        fprintf(stderr, "Error: memoria insuficiente para map1_N.\n");
        exit(EXIT_FAILURE);
    }

    for (unsigned int i = min_support_abs; i <= max_support; i++) {
        for (unsigned int j = 0; j < support_inv_count[i]; j++) {
            unsigned int item = support_inv[i][j];
            uno_frecuentes->items[uno_frecuentes->items_count] = item;
            uno_frecuentes->map1_N[item] = uno_frecuentes->items_count + 1;
            uno_frecuentes->items_support[uno_frecuentes->items_count++] = i;
        }
    }

    if (uno_frecuentes->items_count > 0) {
        unsigned int* shrunk_items = (unsigned int*) realloc(
            uno_frecuentes->items,
            uno_frecuentes->items_count * sizeof(unsigned int));
        unsigned int* shrunk_supports = (unsigned int*) realloc(
            uno_frecuentes->items_support,
            uno_frecuentes->items_count * sizeof(unsigned int));
        if (shrunk_items) uno_frecuentes->items = shrunk_items;
        if (shrunk_supports) uno_frecuentes->items_support = shrunk_supports;
    }

    b->btiItemsCountLastRow = transactions_count % 32;
    b->btiCountRow = (b->btiItemsCountLastRow == 0)
                         ? transactions_count / 32
                         : transactions_count / 32 + 1;
    b->btiCountColumns = uno_frecuentes->items_count;

    const size_t total_words =
        (size_t) b->btiCountColumns * (size_t) b->btiCountRow;
    b->bti_data = (unsigned int*) calloc(total_words, sizeof(unsigned int));
    b->bti = (unsigned int**) malloc(
        b->btiCountColumns * sizeof(unsigned int*));

    if ((total_words > 0 && !b->bti_data) ||
        (b->btiCountColumns > 0 && !b->bti)) {
        fprintf(stderr,
                "Error: memoria insuficiente para la matriz vertical bitwise "
                "(%u columnas x %u palabras).\n",
                b->btiCountColumns, b->btiCountRow);
        exit(EXIT_FAILURE);
    }

    for (unsigned int i = 0; i < b->btiCountColumns; i++) {
        b->bti[i] = &b->bti_data[(size_t) i * b->btiCountRow];
    }

	double frequent_setup_done = elapsed_clock_seconds();
	if (transaction_cache_path)
		build_vertical_matrix_cache(transaction_cache_path, b, uno_frecuentes->map1_N);
	else
		build_vertical_matrix(fileName, b, uno_frecuentes->map1_N);
	double matrix_done = elapsed_clock_seconds();
	input_parsing_seconds = input_done - input_start;
	frequent_item_setup_seconds = frequent_setup_done - input_done;
	vertical_matrix_seconds = matrix_done - frequent_setup_done;

    free(unique_check);
    free(unique_items);
    free(unique_supports);
    for (unsigned int i = min_support_abs; i <= max_support; i++) {
        free(support_inv[i]);
    }
    free(support_inv);
    free(support_inv_count);
    free(support_inv_size);
}

#if MFICT_TIMERS
#define TIMER_START(v) double v = elapsed_clock_seconds()
#define TIMER_ADD(field, v) (index_metrics.field += elapsed_clock_seconds() - (v))
#else
#define TIMER_START(v) ((void)0)
#define TIMER_ADD(field, v) ((void)0)
#endif

/* Exact containment test.  Both arrays hold frequent-item ranks in strictly
 * increasing (search) order, so ranks are compared directly. */
static inline int is_subset(const uint32_t* subset, unsigned int subset_count,
                            const uint32_t* superset, unsigned int superset_count) {
	unsigned int subset_pos = 0U;
	unsigned int superset_pos = 0U;

	if (subset_count > superset_count)
		return 0;

	while (subset_pos < subset_count && superset_pos < superset_count) {
		const uint32_t subset_rank = subset[subset_pos];
		const uint32_t superset_rank = superset[superset_pos];
		if (subset_rank == superset_rank) {
			subset_pos++;
			superset_pos++;
		} else if (superset_rank < subset_rank) {
			superset_pos++;
		} else {
			return 0;
		}
	}
	return subset_pos == subset_count;
}

static inline int is_subset_of_mfi(const uint32_t* ranks, unsigned int count, uint32_t id) {
	const Itemset* m = &mfi_store[id];
	return is_subset(ranks, count, mfi_rank_arena + m->offset, m->size);
}

/* Backward maximality test.  ranks: candidate as frequent-item ranks;
 * items: the same candidate as item identifiers (the subset hash of the
 * paper is defined over item identifiers in search order). */
int is_maximal(const uint32_t* ranks, const unsigned int* items, unsigned int itemset_count) {
	TIMER_START(query_start);
	unsigned long int h = 1;
	unsigned int seed = HASH_MULTIPLIER;
	unsigned int key;
	index_metrics.queries++;
	/* MFIs longer than the candidate = all stored MFIs minus those of length <= itemset_count. */
	{
		uint64_t not_longer = 0;
		for (unsigned int length = 1U; length <= itemset_count && length < maximal_list_count; length++)
			not_longer += maximal_list[length].count;
		index_metrics.linear_candidate_pool += mfis_stored_total - not_longer;
	}

	if (maximality_mode == MAXIMALITY_LINEAR) {
		for (unsigned int length = itemset_count + 1U; length < maximal_list_count; length++) {
			for (unsigned int j = 0; j < maximal_list[length].count; j++) {
				index_metrics.exact_subset_tests++;
				if (is_subset_of_mfi(ranks, itemset_count, maximal_list[length].ids[j])) {
					index_metrics.rejected_candidates++;
					TIMER_ADD(query_seconds, query_start);
					return 0;
				}
			}
		}
		index_metrics.accepted_candidates++;
		TIMER_ADD(query_seconds, query_start);
		return 1;
	}

	for (unsigned int i = 0; i < itemset_count; i++)
	    h = ((h * seed) + items[i]) % hash_table_size;

	key = (unsigned int)h;

	if(bloom[key].sets_count == 0) {
		index_metrics.empty_bucket_queries++;
	} else {
		index_metrics.nonempty_bucket_queries++;
		if (bloom[key].sets_count > index_metrics.max_queried_bucket_size)
			index_metrics.max_queried_bucket_size = bloom[key].sets_count;

		const uint32_t* refs = bloom[key].sets;
		for(unsigned int j = 0; j < bloom[key].sets_count; j++) {
			index_metrics.bucket_references_visited++;
			const Itemset* m = &mfi_store[refs[j]];
			if (m->size > itemset_count) {
				index_metrics.exact_subset_tests++;
				if (is_subset(ranks, itemset_count, mfi_rank_arena + m->offset, m->size)) {
					index_metrics.rejected_candidates++;
					TIMER_ADD(query_seconds, query_start);
					return 0;
				}
			} else {
				index_metrics.references_skipped_by_length++;
			}
		}
	}

	/* MFIs longer than the cutoff are deliberately not expanded into
	 * all 2^|M| subsets.  They are checked exactly here, preserving retrieval
	 * completeness without exponential index construction. */
	if (index_metrics.overflow_mfis > 0U) {
		unsigned int first_length = itemset_count + 1U;
		if (first_length <= index_subset_limit)
			first_length = index_subset_limit + 1U;
		if (first_length < maximal_list_count) {
			index_metrics.overflow_queries++;
			for (unsigned int length = first_length; length < maximal_list_count; length++) {
				for (unsigned int j = 0; j < maximal_list[length].count; j++) {
					index_metrics.overflow_candidates_visited++;
					index_metrics.overflow_exact_subset_tests++;
					index_metrics.exact_subset_tests++;
					if (is_subset_of_mfi(ranks, itemset_count, maximal_list[length].ids[j])) {
						index_metrics.rejected_candidates++;
						TIMER_ADD(query_seconds, query_start);
						return 0;
					}
				}
			}
		}
	}
	index_metrics.accepted_candidates++;
	TIMER_ADD(query_seconds, query_start);
	return 1;
}

/* Per-depth block buffers, reused across siblings: the list built at depth d
 * is consumed by the recursive call (which writes only at depth d+1) before the
 * next sibling at depth d overwrites it.  Replaces one malloc/free per node. */
typedef struct { Block* blocks; size_t capacity; } BlockBuffer;
static BlockBuffer* block_buffers;

static Block* block_buffer_for_depth(unsigned int depth, size_t needed) {
	BlockBuffer* buffer = &block_buffers[depth];
	if (needed > buffer->capacity) {
		size_t capacity = buffer->capacity ? buffer->capacity : 64U;
		while (capacity < needed) capacity *= 2U;
		Block* grown = (Block*) realloc(buffer->blocks, capacity * sizeof(Block));
		if (!grown) fail_limit("Memory allocation failed while creating a block list.");
		buffer->blocks = grown;
		buffer->capacity = capacity;
	}
	return buffer->blocks;
}

static int v3_skip_index_fwd = 0;
static void index_insert_items(const unsigned int* items, unsigned int count, uint32_t id) {
		const uint32_t subset_count = 1U << count;
		unsigned int* hv = subset_hash_scratch;
		hv[0] = (unsigned int)(1UL % hash_table_size);
		for (uint32_t mask = 1U; mask < subset_count - 1U; mask++) {
			const unsigned int high = 31U - (unsigned int)__builtin_clz(mask);
			const unsigned int key = (unsigned int)(
				((unsigned long int)hv[mask ^ (1U << high)] * HASH_MULTIPLIER + items[high]) % hash_table_size);
			hv[mask] = key;
			Bloom* bucket = &bloom[key];
			if (bucket->sets_count == 0U)
				index_metrics.nonempty_buckets++;
			if (bucket->sets_count == bucket->capacity) {
				if (bucket->capacity > UINT32_MAX / 2U)
					fail_limit("Index-bucket capacity overflow.");
				unsigned int new_capacity = bucket->capacity ? bucket->capacity * 2U : 4U;
				uint32_t* grown = (uint32_t*) realloc(bucket->sets, (size_t)new_capacity * sizeof(uint32_t));
				if (!grown) fail_limit("Memory allocation failed while growing an index bucket.");
				index_metrics.allocated_reference_slots += new_capacity - bucket->capacity;
				bucket->sets = grown;
				bucket->capacity = new_capacity;
			}
			bucket->sets[bucket->sets_count++] = id;
			index_metrics.indexed_references++;
		}
}
/* mode 8: the bucket table is created on the first indexed MFI and grows (x4, full rehash of the indexed MFIs)
 * when references exceed 2 buckets each; the cap is the configured table size. Output is unaffected. */
static int v3_check = 8; static int v8_rule = 0; /* 0 measured costs, 1 comparison of counts, 2 index every MFI within the length limit */ static unsigned int v8_cap = 0; static uint32_t* v8_ids = NULL; static size_t v8_n = 0, v8_capn = 0;
static void v8_rehash(unsigned int newsize) {
	for (unsigned int i = 0; i < hash_table_size; i++) free(bloom[i].sets);
	free(bloom); hash_table_size = newsize; bloom = (Bloom*) calloc(hash_table_size, sizeof(Bloom));
	if (!bloom) fail_limit("oom index table");
	index_metrics.indexed_references = 0; index_metrics.nonempty_buckets = 0; index_metrics.allocated_reference_slots = 0;
	unsigned int tmp[64];
	for (size_t k = 0; k < v8_n; k++) { const Itemset* m = &mfi_store[v8_ids[k]]; const uint32_t* r = mfi_rank_arena + m->offset;
		for (unsigned int i = 0; i < m->size; i++) tmp[i] = uno_frecuentes->items[r[i]];
		index_insert_items(tmp, m->size, v8_ids[k]); }
}
static void v8_ensure_table(unsigned int count) {
	if (v3_check != 8) return;
	if (!bloom) { v8_cap = hash_table_size; hash_table_size = v8_cap < (1U<<14) ? v8_cap : (1U<<14); bloom = (Bloom*) calloc(hash_table_size, sizeof(Bloom)); if (!bloom) fail_limit("oom index table"); }
	uint64_t refs = index_metrics.indexed_references + ((((uint64_t)1) << count) - 2U);
	if (refs > 2ULL * hash_table_size && hash_table_size < v8_cap) { unsigned int ns = hash_table_size; while (refs > 2ULL*ns && ns < v8_cap) ns = (ns*4U < v8_cap) ? ns*4U : v8_cap; v8_rehash(ns); }
}
static void v8_note_indexed(uint32_t id) {
	if (v3_check != 8) return;
	if (v8_n == v8_capn) { v8_capn = v8_capn ? v8_capn*2 : 1024; v8_ids = realloc(v8_ids, v8_capn*sizeof(uint32_t)); if (!v8_ids) fail_limit("oom v8"); }
	v8_ids[v8_n++] = id;
}

static void store_maximal(const uint32_t* ranks, const unsigned int* items,
                          unsigned int count, unsigned int support) {
	MaximalList* target_list = &maximal_list[count];
	if (target_list->count == target_list->capacity) {
		if (target_list->capacity > UINT32_MAX / 2U)
			fail_limit("MFI-list capacity overflow.");
		unsigned int new_capacity = target_list->capacity ? target_list->capacity * 2U : 16U;
		uint32_t* grown = (uint32_t*) realloc(target_list->ids, (size_t)new_capacity * sizeof(uint32_t));
		if (!grown) fail_limit("Memory allocation failed while growing an MFI list.");
		target_list->ids = grown;
		target_list->capacity = new_capacity;
	}
	if (mfi_store_count == mfi_store_capacity) {
		if (mfi_store_capacity > UINT32_MAX / 2U)
			fail_limit("Total MFI counter overflow.");
		uint32_t new_capacity = mfi_store_capacity ? mfi_store_capacity * 2U : 1024U;
		Itemset* grown = (Itemset*) realloc(mfi_store, (size_t)new_capacity * sizeof(Itemset));
		if (!grown) fail_limit("Memory allocation failed while storing an MFI.");
		mfi_store = grown;
		mfi_store_capacity = new_capacity;
	}
	if (mfi_rank_arena_used + count > mfi_rank_arena_capacity) {
		uint64_t new_capacity = mfi_rank_arena_capacity ? mfi_rank_arena_capacity : 4096U;
		while (new_capacity < mfi_rank_arena_used + count) new_capacity *= 2U;
		uint32_t* grown = (uint32_t*) realloc(mfi_rank_arena, (size_t)new_capacity * sizeof(uint32_t));
		if (!grown) fail_limit("Memory allocation failed while storing MFI items.");
		mfi_rank_arena = grown;
		mfi_rank_arena_capacity = new_capacity;
	}
	const uint32_t id = mfi_store_count++;
	Itemset* new_maximal = &mfi_store[id];
	new_maximal->offset = mfi_rank_arena_used;
	new_maximal->size = (uint32_t)count;
	new_maximal->sup = support;
	memcpy(mfi_rank_arena + mfi_rank_arena_used, ranks, (size_t)count * sizeof(uint32_t));
	mfi_rank_arena_used += count;
	target_list->ids[target_list->count] = id;

	if (maximality_mode == MAXIMALITY_INDEXED && count <= index_subset_limit && !v3_skip_index_fwd) {
		TIMER_START(construction_start);
		/* h(mask) for every nonempty proper subset, in increasing mask order.
		 * Removing the highest selected position p from mask gives a mask
		 * already processed, and h(mask) = (h(rest) * a + item_p) mod m, which is
		 * exactly the per-update modular recurrence of the definition. */
		v8_ensure_table(count);
		index_insert_items(items, count, id);
		v8_note_indexed(id);
		index_metrics.fully_indexed_mfis++;
		TIMER_ADD(construction_seconds, construction_start);
	} else if (maximality_mode == MAXIMALITY_INDEXED) {
		index_metrics.overflow_mfis++;
	}
	target_list->count++;
	mfis_stored_total++;
}

static uint64_t support_words_examined = 0, support_extensions = 0;
// Función recursiva para encontrar patrones frecuentes maximales
// current_ranks / current_items: the current itemset as ranks and as item identifiers.
void find_maximal_frequent(Bti* b, uint32_t* current_ranks, unsigned int* current_items,
		int current_count, const BlockList* current_block, int start,
		unsigned int min_support, unsigned int current_support, unsigned int* maximal_total) {

	BlockList new_block = {NULL, 0};
	unsigned int temp;
	unsigned int new_support = 0;
	unsigned int tail_pruning = 0;
	if ((unsigned int)current_count > index_metrics.max_depth_reached)
		index_metrics.max_depth_reached = (unsigned int)current_count;

	// Explorar extensiones del conjunto actual
	int has_frequent_superset = 0;

	for (int i = start; !tail_pruning && (i < (int)uno_frecuentes->items_count); i++)
	{
		current_ranks[current_count] = (uint32_t)i;
		current_items[current_count] = uno_frecuentes->items[i];

		// calcular el soporte y crear el nuevo block
		new_support = 0;
		if ((current_count + 1) == 1)
		{
			/* Contract the singleton column once: its nonzero words become the
			 * block list from which every 2-itemset of this branch is built, so
			 * level 2 visits only the words where item i occurs instead of the
			 * full btiCountRow words.  Supports and block lists are unchanged. */
			new_support = uno_frecuentes->items_support[i];
			new_block.blocks = block_buffer_for_depth(0U, b->btiCountRow);
			unsigned int total_blocks = 0;
			const unsigned int* column = b->bti[i];
			for (unsigned int z = 0; z < b->btiCountRow; z++)
			{
#ifdef KEEP_ZERO_BLOCKS
				new_block.blocks[total_blocks++] = (Block){column[z], z};
#else
				if (column[z] != 0U)
					new_block.blocks[total_blocks++] = (Block){column[z], z};
#endif
			}
			support_words_examined += b->btiCountRow;
			new_block.count = total_blocks;
		}
		else
		{
			new_block.blocks = block_buffer_for_depth((unsigned int)current_count, current_block->count);
			unsigned int valid_count = 0;
			const unsigned int* column = b->bti[i];
			const Block* parent = current_block->blocks;
			for (unsigned int z = 0; z < current_block->count; z++)
			{
				temp = parent[z].value & column[parent[z].number];
#ifdef KEEP_ZERO_BLOCKS
				new_support += (unsigned int)_mm_popcnt_u32(temp);
				new_block.blocks[valid_count] = (Block){temp, parent[z].number};
				valid_count++;
#else
				if (temp > 0)
				{
					new_support += (unsigned int)_mm_popcnt_u32(temp);
					new_block.blocks[valid_count] = (Block){temp, parent[z].number};
					valid_count++;
				}
#endif
			}
			new_block.count = valid_count;
			support_words_examined += current_block->count;
			support_extensions++;
		}

		if (new_support >= min_support)
		{
			if (new_support == current_support)
				tail_pruning = 1;

			has_frequent_superset = 1; // Tiene un superconjunto frecuente
			find_maximal_frequent(b, current_ranks, current_items, current_count + 1, &new_block,
			                      i + 1, min_support, new_support, maximal_total);
		}
	}

	// Si no tiene superconjuntos frecuentes, verificar si es maximal
	/* The empty set is not reported as an MFI when no frequent 1-item exists. */
	if (current_count > 0 && !has_frequent_superset &&
	    is_maximal(current_ranks, current_items, (unsigned int)current_count)) {
		if (*maximal_total == UINT32_MAX)
			fail_limit("Total MFI counter overflow.");
		store_maximal(current_ranks, current_items, (unsigned int)current_count, current_support);
		(*maximal_total)++;
	}
}


/* ===================== V3 prototype (A: combine set, B: lookahead, C: adaptive check) ===================== */
typedef struct { Block* blocks; unsigned int count; const unsigned int* dense; } V3S;
static uint32_t** v3_dbuf; static double v3_dense_thr = 0.5; static uint64_t v3_dense_nodes = 0;
static inline uint64_t v3_ld64(const unsigned int* p) { uint64_t x; memcpy(&x, p, 8); return x; }
/* popcount of (a & b) over words [lo, hi) */
static inline unsigned int v3_andpop(const unsigned int* a, const unsigned int* b, unsigned int lo, unsigned int hi) {
	unsigned int s = 0, z = lo;
	for (; z + 2U <= hi; z += 2U) s += (unsigned int)__builtin_popcountll(v3_ld64(a+z) & v3_ld64(b+z));
	if (z < hi) s += (unsigned int)_mm_popcnt_u32(a[z] & b[z]);
	return s;
}
#define V3F (v3_check >= 4 && v3_check <= 8)
static MaximalList* v3_lm; static uint64_t* v3_bits = NULL; static size_t v3_bits_cap = 0; static unsigned int v3_bw = 0; static uint64_t v3_focus_scans = 0;
static int v3_enabled = 1, v3_lookahead = 2, v3_fhut = 0; /* check: 0 index,1 linear,2 direct,3 adaptive */
static uint64_t v3_budget = (uint64_t)1 << 26;
static double v3_ratio = -1.0; static int v3_online = 0; static double v3_ins_t = 0, v3_ins_refs = 0, v3_dir_t = 0, v3_dir_w = 0; static uint64_t v3_ratio_updates = 0; static double v3_cd_sum = 0.0; static uint64_t v3_mfis = 0; static Block* v3_fh[2]; static size_t v3_fh_cap = 0;
static uint64_t v3_refs = 0;
static uint64_t v3_leaves=0, v3_hut_prunes=0, v3_fhut_hits=0, v3_direct_used=0, v3_index_used=0, v3_pep=0, v3_hut_queries=0, v3_direct_words=0, v3_ovf_tests=0;
static unsigned int v3_theta;
static Bti* v3_b;
/* MFIs not in the subset index (long or over budget), by length */
static MaximalList* v3_ovf;
static uint64_t v3_ovf_total = 0;
/* per-depth frequent-extension lists for the direct check */
typedef struct { uint32_t* items; unsigned int* sup; unsigned int n; unsigned int pos; } V3Level;
static V3Level* v3_levels;
static unsigned int v3_depth_cap;
static uint32_t* v3_sorted;  static unsigned int* v3_sorted_items;
static uint32_t* v3_tmpranks;

static void v3_ovf_add(unsigned int len, uint32_t id) {
	MaximalList* l = &v3_ovf[len];
	if (l->count == l->capacity) { unsigned int nc = l->capacity ? l->capacity*2U : 16U; l->ids = realloc(l->ids, (size_t)nc*sizeof(uint32_t)); if(!l->ids) fail_limit("oom ovf"); l->capacity = nc; }
	l->ids[l->count++] = id; v3_ovf_total++;
}
static int v3_ovf_any(void){ return v3_ovf_total > 0; }
static int v3_cmp_u32(const void* a, const void* b){ uint32_t x=*(const uint32_t*)a, y=*(const uint32_t*)b; return x<y?-1:x>y; }

/* Is the sorted itemset Z (ranks) contained in a known MFI of size >= min_size? Uses index when possible. */
static int v3_has_superset(const uint32_t* z, unsigned int n, unsigned int min_size, int use_index) {
	if (use_index && maximality_mode == MAXIMALITY_INDEXED && n <= index_subset_limit && n > 0) {
		unsigned long h = 1;
		for (unsigned int i = 0; i < n; i++) h = ((h * HASH_MULTIPLIER) + uno_frecuentes->items[z[i]]) % hash_table_size;
		const Bloom* bk = &bloom[(unsigned int)h];
		for (unsigned int j = 0; j < bk->sets_count; j++) {
			const Itemset* m = &mfi_store[bk->sets[j]];
			if (m->size >= min_size) { index_metrics.exact_subset_tests++; if (is_subset(z, n, mfi_rank_arena + m->offset, m->size)) return 1; }
		}
		for (unsigned int len = min_size; len < maximal_list_count; len++)
			for (unsigned int j = 0; j < v3_ovf[len].count; j++) { v3_ovf_tests++; if (is_subset_of_mfi(z, n, v3_ovf[len].ids[j])) return 1; }
		return 0;
	}
	for (unsigned int len = min_size; len < maximal_list_count; len++)
		for (unsigned int j = 0; j < maximal_list[len].count; j++) { index_metrics.exact_subset_tests++; if (is_subset_of_mfi(z, n, maximal_list[len].ids[j])) return 1; }
	return 0;
}

static inline unsigned int v3_support(const V3S* p, unsigned int col_rank, unsigned int theta, int abandon) {
	const unsigned int* col = v3_b->bti[col_rank];
	if (p->dense) {
		const unsigned int K = p->count; unsigned int s = 0, z = 0;
		while (z < K) { unsigned int hi = z + 512U < K ? z + 512U : K; s += v3_andpop(p->dense, col, z, hi); z = hi;
			if (abandon && z < K && s + 32U*(K - z) < theta) { support_words_examined += z; return 0; } }
		support_words_examined += K; return s;
	}
	unsigned int s = 0, n = p->count;
	const Block* bl = p->blocks;
	for (unsigned int z = 0; z < n; z++) {
		s += (unsigned int)_mm_popcnt_u32(bl[z].value & col[bl[z].number]);
		if (abandon && ((z & 63U) == 63U) && s + 32U*(n - z - 1U) < theta) { support_words_examined += z + 1U; return 0; }
	}
	support_words_examined += n;
	return s;
}

/* direct check: is any item from earlier siblings at any level frequent with X? cost estimate in words */
static uint64_t v3_direct_cost(unsigned int depth, const V3S* p) {
	uint64_t c = 0; for (unsigned int d = 0; d < depth; d++) c += v3_levels[d].pos; return c * (uint64_t)p->count;
}
static int v3_direct_maximal_raw(unsigned int depth, const V3S* p);
static void v3_update_ratio(void) {
	if (v3_ins_refs >= 4096.0 && v3_dir_w >= 65536.0) { v3_ratio = (v3_ins_t / v3_ins_refs) / (v3_dir_t / v3_dir_w); v3_ratio_updates++; }
}
static int v3_direct_maximal(unsigned int depth, const V3S* p) {
	if (!v3_online || (v3_direct_used & 7U)) return v3_direct_maximal_raw(depth, p);
	uint64_t w0 = v3_direct_words; double t0 = elapsed_clock_seconds();
	int r = v3_direct_maximal_raw(depth, p);
	v3_dir_t += elapsed_clock_seconds() - t0; v3_dir_w += (double)(v3_direct_words - w0); v3_update_ratio();
	return r;
}
static int v3_direct_maximal_raw(unsigned int depth, const V3S* p) {
	for (unsigned int d = 0; d < depth; d++) {
		const V3Level* L = &v3_levels[d];
		for (unsigned int k = 0; k < L->pos; k++) {
			const unsigned int* col = v3_b->bti[L->items[k]];
			if (p->dense) {
				const unsigned int K = p->count; unsigned int s = 0, z = 0;
				while (z < K) { unsigned int hi = z + 256U < K ? z + 256U : K; s += v3_andpop(p->dense, col, z, hi); z = hi;
					if (s >= v3_theta) { v3_direct_words += z; return 0; }
					if (z < K && s + 32U*(K - z) < v3_theta) break; }
				v3_direct_words += z;
				continue;
			}
			unsigned int s = 0, n = p->count; const Block* bl = p->blocks;
			for (unsigned int z = 0; z < n; z++) {
				s += (unsigned int)_mm_popcnt_u32(bl[z].value & col[bl[z].number]);
				if (s >= v3_theta) { v3_direct_words += z+1; return 0; }
				if (((z & 63U) == 63U) && s + 32U*(n - z - 1U) < v3_theta) { v3_direct_words += z+1; goto next; }
			}
			v3_direct_words += n;
			next: ;
		}
	}
	return 1;
}

static inline void v3_lm_push(MaximalList* l, uint32_t id) {
	if (l->count == l->capacity) { unsigned int nc = l->capacity ? l->capacity*2U : 64U; l->ids = realloc(l->ids, (size_t)nc*sizeof(uint32_t)); if (!l->ids) fail_limit("oom lm"); l->capacity = nc; }
	l->ids[l->count++] = id;
}
static int v3_index_has(const uint32_t* z, unsigned int n, unsigned int min_size) {
	if (n > index_subset_limit || n == 0) return 0;
	unsigned long h = 1;
	for (unsigned int i = 0; i < n; i++) h = ((h * HASH_MULTIPLIER) + uno_frecuentes->items[z[i]]) % hash_table_size;
	const Bloom* bk = &bloom[(unsigned int)h];
	for (unsigned int j = 0; j < bk->sets_count; j++) { const Itemset* m = &mfi_store[bk->sets[j]]; if (m->size >= min_size) { index_metrics.exact_subset_tests++; if (is_subset(z, n, mfi_rank_arena + m->offset, m->size)) return 1; } }
	return 0;
}
static inline int v3_mfi_has(uint32_t id, uint32_t rank) {
	if (v3_bw) return (int)((v3_bits[(size_t)id*v3_bw + (rank >> 6)] >> (rank & 63U)) & 1U);
	const Itemset* m = &mfi_store[id]; const uint32_t* a = mfi_rank_arena + m->offset; unsigned int lo = 0, hi = m->size;
	while (lo < hi) { unsigned int mid = (lo + hi) >> 1; if (a[mid] < rank) lo = mid + 1; else hi = mid; }
	return lo < m->size && a[lo] == rank;
}
static unsigned int v3_cur_depth = 0;
/* mode 7: index an MFI only when its measured insertion cost is below the measured cost of carrying it in the local lists */
static double v3_scan_t = 0.0, v3_scan_n = 0.0; static uint64_t v3_listed = 0, v3_prop_ctr = 0, v3_m7_idx = 0, v3_m7_explore = 0; static unsigned int v3_idx_maxn = 0; static double v3_scan_sz[65]; static uint64_t v3_listed_sz[65], v3_prop_scans = 0;
static inline int v3_probe_ok(unsigned int n) { return v3_check < 7 || n < v3_idx_maxn; }
static void v3_store(const uint32_t* sorted, unsigned int n, unsigned int sup, unsigned int* total) {
	for (unsigned int i = 0; i < n; i++) v3_sorted_items[i] = uno_frecuentes->items[sorted[i]];
	int idx = (maximality_mode == MAXIMALITY_INDEXED && n <= index_subset_limit);
	if (idx && v3_check == 6) { double mhat = (double)v3_focus_scans / (double)(v3_mfis ? v3_mfis : 1); if ((double)((((uint64_t)1) << n) - 2U) > mhat) idx = 0; }
	if (idx && v3_check == 8) {
		double refs = (double)((((uint64_t)1) << n) - 2U); unsigned int nz = n < 64 ? n : 64;
		double mg = (double)v3_focus_scans / (double)(v3_listed ? v3_listed : 1);
		double mh = (v3_listed_sz[nz] >= 16 && v3_scan_n > 0) ? (v3_scan_sz[nz] / v3_scan_n) * (double)v3_prop_scans / (double)v3_listed_sz[nz] : mg;
		if (v3_ins_refs < 4096.0) { idx = (refs <= 256.0); v3_m7_explore += idx; }
		else if (v3_scan_n < 65536.0) { if (refs > mg) idx = 0; }
		else if ((v3_ins_t / v3_ins_refs) * refs > (v3_scan_t / v3_scan_n) * mh) idx = 0;
		if (v8_rule == 1) { double mc = (double)v3_focus_scans / (double)(v3_mfis ? v3_mfis : 1); idx = !(refs > mc); }
		else if (v8_rule == 2) idx = 1;
	}
	if (idx && v3_check == 7) {
		double refs = (double)((((uint64_t)1) << n) - 2U);
		if (v3_ins_refs < 4096.0) { idx = (refs <= 256.0); v3_m7_explore += idx; }
		else if (v3_scan_n < 65536.0) { double mhat = (double)v3_focus_scans / (double)(v3_listed ? v3_listed : 1); if (refs > mhat) idx = 0; }
		else { double mhat = (double)v3_focus_scans / (double)(v3_listed ? v3_listed : 1);
			if ((v3_ins_t / v3_ins_refs) * refs > (v3_scan_t / v3_scan_n) * mhat) idx = 0; }
	}
	if (idx && v3_check == 3) {
		double dhat = v3_cd_sum / (double)(v3_mfis ? v3_mfis : 1);
		if (v3_ratio * (double)((((uint64_t)1) << n) - 2U) > dhat) idx = 0;
		if (v3_refs + (((uint64_t)1 << n) - 2U) > v3_budget) idx = 0;
	}
	v3_mfis++;
	v3_skip_index_fwd = !idx;
	double ts0 = (v3_online && idx) ? elapsed_clock_seconds() : 0.0;
	store_maximal(sorted, v3_sorted_items, n, sup);
	if (v3_online && idx) { v3_ins_t += elapsed_clock_seconds() - ts0; v3_ins_refs += (double)((((uint64_t)1) << n) - 2U); v3_update_ratio(); }
	v3_skip_index_fwd = 0;
	if (idx) { v3_refs += ((uint64_t)1 << n) - 2U; if (n > v3_idx_maxn) v3_idx_maxn = n; if (v3_check >= 7) v3_m7_idx++; } else { v3_ovf_add(n, mfi_store_count - 1U); v3_listed++; v3_listed_sz[n < 64 ? n : 64]++; }
	if (V3F && !idx) {
		uint32_t id = mfi_store_count - 1U;
		if (v3_bw) { if (v3_bits_cap <= id) { size_t nc = v3_bits_cap ? v3_bits_cap*2U : 1024U; while (nc <= id) nc *= 2U; v3_bits = realloc(v3_bits, nc*v3_bw*sizeof(uint64_t)); if (!v3_bits) fail_limit("oom bits"); v3_bits_cap = nc; }
			uint64_t* bb = v3_bits + (size_t)id*v3_bw; memset(bb, 0, v3_bw*sizeof(uint64_t)); for (unsigned int i = 0; i < n; i++) bb[sorted[i] >> 6] |= 1ULL << (sorted[i] & 63U); }
		v3_lm_push(&v3_lm[v3_cur_depth], id);
	}
	(*total)++;
}

/* X = head[0..hn), P = state of X (NULL at root), tail = candidate ranks (frequent with parent) */
static void v3_dfs(uint32_t* head, unsigned int hn, const V3S* P, unsigned int supX,
                   const uint32_t* tail, unsigned int tn, unsigned int depth, unsigned int* total) {
	V3Level* L = &v3_levels[depth];
	if (tn > 0) { L->items = realloc(L->items, (size_t)tn*sizeof(uint32_t)); L->sup = realloc(L->sup, (size_t)tn*sizeof(unsigned int)); }
	unsigned int nf = 0, hn0 = hn;
	/* A: combine set (test every tail item once at this node) + PEP */
	for (unsigned int k = 0; k < tn; k++) {
		unsigned int s;
		if (P == NULL) s = uno_frecuentes->items_support[tail[k]];
		else { s = v3_support(P, tail[k], v3_theta, 1); support_extensions++; }
		if (s < v3_theta) continue;
		if (P != NULL && s == supX) { head[hn++] = tail[k]; v3_pep++; continue; }
		L->items[nf] = tail[k]; L->sup[nf] = s; nf++;
	}
	/* dynamic reordering: increasing support (insertion sort keyed by sup, stable) */
	for (unsigned int a = 1; a < nf; a++) { uint32_t it = L->items[a]; unsigned int sv = L->sup[a]; int b = (int)a - 1;
		while (b >= 0 && L->sup[b] > sv) { L->items[b+1] = L->items[b]; L->sup[b+1] = L->sup[b]; b--; }
		L->items[b+1] = it; L->sup[b+1] = sv; }
	L->n = nf; L->pos = 0;
	if (V3F && hn > hn0) {
		MaximalList* lm = &v3_lm[depth]; unsigned int q = 0;
		for (unsigned int j = 0; j < lm->count; j++) { uint32_t id = lm->ids[j]; int ok = 1; for (unsigned int h = hn0; h < hn && ok; h++) ok = v3_mfi_has(id, head[h]); if (ok) lm->ids[q++] = id; }
		v3_focus_scans += lm->count; lm->count = q;
	}
	v3_cur_depth = depth;

	if (nf == 0) {
		if (hn == 0) return;
		v3_leaves++;
		memcpy(v3_sorted, head, hn*sizeof(uint32_t)); qsort(v3_sorted, hn, sizeof(uint32_t), v3_cmp_u32);
		int maximal;
		index_metrics.queries++;
		if (V3F) { maximal = (v3_lm[depth].count == 0); if (maximal && v3_check >= 5 && v3_probe_ok(hn)) maximal = !v3_index_has(v3_sorted, hn, hn+1); }
		else if (v3_check == 2) { v3_direct_used++; maximal = v3_direct_maximal(depth, P); }
		else if (v3_check == 3) {
			/* cost of index path ~ refs in bucket + unindexed MFIs longer than X; direct ~ candidates*words */
			uint64_t ci = 0; for (unsigned int len = hn+1; len < maximal_list_count; len++) ci += (uint64_t)v3_ovf[len].count * 4U;
			if (hn <= index_subset_limit) { unsigned long h = 1; for (unsigned int i=0;i<hn;i++) h=((h*HASH_MULTIPLIER)+uno_frecuentes->items[v3_sorted[i]])%hash_table_size; ci += bloom[(unsigned int)h].sets_count * 4U; }
			uint64_t cd = v3_direct_cost(depth, P); v3_cd_sum += (double)cd;
			if (cd < ci) { v3_direct_used++; maximal = v3_direct_maximal(depth, P); }
			else { v3_index_used++; maximal = !v3_has_superset(v3_sorted, hn, hn+1, 1); }
		} else { v3_index_used++; maximal = !v3_has_superset(v3_sorted, hn, hn+1, v3_check == 0); }
		if (maximal) v3_store(v3_sorted, hn, supX, total);
		return;
	}
	/* B2: FHUT: if X u combine-set is frequent it is the only candidate MFI of the subtree */
	if ((v3_lookahead & 2) && P != NULL && nf > 1) {
		if (v3_fh_cap < P->count) { v3_fh_cap = P->count * 2U; v3_fh[0] = realloc(v3_fh[0], v3_fh_cap*sizeof(Block)); v3_fh[1] = realloc(v3_fh[1], v3_fh_cap*sizeof(Block)); }
		const Block* src = P->blocks; unsigned int sn = P->count; unsigned int s = 0; int buf = 0;
		for (unsigned int k = 0; k < nf; k++) {
			const unsigned int* col = v3_b->bti[L->items[k]]; Block* dst = v3_fh[buf]; unsigned int c = 0; s = 0;
			if (k == 0 && P->dense) { for (unsigned int z = 0; z < sn; z++) { unsigned int t = P->dense[z] & col[z]; if (t) { dst[c++] = (Block){t, z}; s += (unsigned int)_mm_popcnt_u32(t); } } }
			else for (unsigned int z = 0; z < sn; z++) { unsigned int t = src[z].value & col[src[z].number]; if (t) { dst[c++] = (Block){t, src[z].number}; s += (unsigned int)_mm_popcnt_u32(t); } }
			support_words_examined += sn;
			src = dst; sn = c; buf ^= 1;
			if (s < v3_theta) break;
		}
		if (s >= v3_theta) {
			v3_fhut_hits++;
			unsigned int zn = hn; for (unsigned int k = 0; k < nf; k++) head[zn++] = L->items[k];
			V3S PZ = { (Block*)src, sn, NULL };
			L->n = 0; L->pos = 0;
			v3_leaves++;
			memcpy(v3_sorted, head, zn*sizeof(uint32_t)); qsort(v3_sorted, zn, sizeof(uint32_t), v3_cmp_u32);
			int maximal; index_metrics.queries++;
			if (V3F) { const MaximalList* lm = &v3_lm[depth]; maximal = 1;
				for (unsigned int j = 0; j < lm->count && maximal; j++) { int all = 1; for (unsigned int k = 0; k < nf && all; k++) all = v3_mfi_has(lm->ids[j], L->items[k]); if (all) maximal = 0; }
				v3_focus_scans += lm->count; if (maximal && v3_check >= 5 && v3_probe_ok(zn)) maximal = !v3_index_has(v3_sorted, zn, zn+1); }
			else if (v3_check == 2) { v3_direct_used++; maximal = v3_direct_maximal(depth, &PZ); }
			else if (v3_check == 3) {
				uint64_t ci = 0; for (unsigned int len = zn+1; len < maximal_list_count; len++) ci += (uint64_t)v3_ovf[len].count * 4U;
				if (zn <= index_subset_limit) { unsigned long h = 1; for (unsigned int i=0;i<zn;i++) h=((h*HASH_MULTIPLIER)+uno_frecuentes->items[v3_sorted[i]])%hash_table_size; ci += (uint64_t)bloom[(unsigned int)h].sets_count * 4U; }
				uint64_t cd = v3_direct_cost(depth, &PZ); v3_cd_sum += (double)cd;
				if (cd < ci) { v3_direct_used++; maximal = v3_direct_maximal(depth, &PZ); }
				else { v3_index_used++; maximal = !v3_has_superset(v3_sorted, zn, zn+1, 1); }
			}
			else { v3_index_used++; maximal = !v3_has_superset(v3_sorted, zn, zn+1, v3_check == 0); }
			v3_cur_depth = depth;
			if (maximal) v3_store(v3_sorted, zn, s, total);
			return;
		}
	}
	/* B: lookahead HUTMFI: X u combine-set contained in a known MFI -> subtree has no new MFI */
	if ((v3_lookahead & 1) && V3F) {
		const MaximalList* lm = &v3_lm[depth];
		for (unsigned int j = 0; j < lm->count; j++) { int all = 1; for (unsigned int k = 0; k < nf && all; k++) all = v3_mfi_has(lm->ids[j], L->items[k]); if (all) { v3_hut_prunes++; return; } }
		v3_focus_scans += lm->count;
	} else if ((v3_lookahead & 1) && *total > 0) {
		unsigned int zn = hn; memcpy(v3_tmpranks, head, hn*sizeof(uint32_t));
		for (unsigned int k = 0; k < nf; k++) v3_tmpranks[zn++] = L->items[k];
		qsort(v3_tmpranks, zn, sizeof(uint32_t), v3_cmp_u32);
		v3_hut_queries++;
		if (v3_has_superset(v3_tmpranks, zn, zn, v3_check != 1 && v3_check != 2)) { v3_hut_prunes++; return; }
	}
	/* children */
	for (unsigned int k = 0; k < nf; k++) {
		L->pos = k;
		const uint32_t it = L->items[k];
		V3S child; child.dense = NULL;
		const unsigned int K = v3_b->btiCountRow;
		if (P == NULL) {
			unsigned int c = 0; const unsigned int* col = v3_b->bti[it];
			for (unsigned int z = 0; z < K; z++) c += (col[z] != 0U);
			support_words_examined += K;
			if ((double)c > v3_dense_thr * (double)K) { child.dense = col; child.count = K; child.blocks = NULL; v3_dense_nodes++; }
			else {
				child.blocks = block_buffer_for_depth(depth, K); c = 0;
				for (unsigned int z = 0; z < K; z++) if (col[z]) child.blocks[c++] = (Block){col[z], z};
				child.count = c;
			}
		} else if (P->dense) {
			if (!v3_dbuf[depth]) { v3_dbuf[depth] = malloc((size_t)K * sizeof(uint32_t) + 8U); if (!v3_dbuf[depth]) fail_limit("oom dense"); }
			uint32_t* dst = v3_dbuf[depth]; const unsigned int* col = v3_b->bti[it]; unsigned int c = 0;
			for (unsigned int z = 0; z < K; z++) { unsigned int t = P->dense[z] & col[z]; dst[z] = t; c += (t != 0U); }
			support_words_examined += K;
			if ((double)c > v3_dense_thr * (double)K) { child.dense = dst; child.count = K; child.blocks = NULL; v3_dense_nodes++; }
			else {
				child.blocks = block_buffer_for_depth(depth, c); unsigned int q = 0;
				for (unsigned int z = 0; z < K; z++) if (dst[z]) child.blocks[q++] = (Block){dst[z], z};
				child.count = q;
			}
		} else {
			child.blocks = block_buffer_for_depth(depth, P->count);
			unsigned int c = 0; const unsigned int* col = v3_b->bti[it];
			for (unsigned int z = 0; z < P->count; z++) { unsigned int t = P->blocks[z].value & col[P->blocks[z].number]; if (t) child.blocks[c++] = (Block){t, P->blocks[z].number}; }
			support_words_examined += P->count;
			child.count = c;
		}
		head[hn] = it;
		unsigned int k0 = 0;
		if (V3F) {
			MaximalList* pl = &v3_lm[depth]; MaximalList* cl = &v3_lm[depth+1]; cl->count = 0;
			v3_prop_scans += pl->count;
			if (v3_check >= 7 && v3_online && pl->count >= 16 && ((++v3_prop_ctr) & 15U) == 0) {
				double t0 = elapsed_clock_seconds();
				for (unsigned int j = 0; j < pl->count; j++) if (v3_mfi_has(pl->ids[j], it)) v3_lm_push(cl, pl->ids[j]);
				v3_scan_t += elapsed_clock_seconds() - t0; v3_scan_n += (double)pl->count;
				if (v3_check == 8) for (unsigned int j = 0; j < pl->count; j++) { unsigned int z = mfi_store[pl->ids[j]].size; v3_scan_sz[z < 64 ? z : 64] += 1.0; }
			} else for (unsigned int j = 0; j < pl->count; j++) if (v3_mfi_has(pl->ids[j], it)) v3_lm_push(cl, pl->ids[j]);
			v3_focus_scans += pl->count; k0 = mfi_store_count;
		}
		v3_dfs(head, hn + 1, &child, L->sup[k], L->items + k + 1, nf - k - 1, depth + 1, total);
		L = &v3_levels[depth];
		if (V3F) { MaximalList* pl = &v3_lm[depth]; MaximalList* cl = &v3_lm[depth+1]; for (unsigned int j = 0; j < cl->count; j++) if (cl->ids[j] >= k0) v3_lm_push(pl, cl->ids[j]); } /* (no realloc of this level below, but keep pointer fresh) */
	}
	(void)hn0;
}


/* C calibration: measured cost of one index reference relative to one examined word, on this machine. */
static double v3_calibrate(void) {
	const size_t W = (size_t)1 << 20, R = (size_t)1 << 17;
	unsigned int* a = malloc(W*sizeof(unsigned int)); unsigned int* c = malloc(W*sizeof(unsigned int)); Block* bl = malloc((W/4)*sizeof(Block));
	uint64_t x = 88172645463325252ULL;
	for (size_t i = 0; i < W; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; a[i] = (unsigned int)x; c[i] = (unsigned int)(x >> 32); }
	for (size_t i = 0; i < W/4; i++) bl[i] = (Block){a[i], (unsigned int)((a[i] ^ c[i]) % W)};
	volatile unsigned int sink = 0;
	double t0 = elapsed_clock_seconds();
	unsigned int s = 0;
	for (int rep = 0; rep < 4; rep++) for (size_t z = 0; z < W/4; z++) { unsigned int t = bl[z].value & c[bl[z].number]; if (t) { s += (unsigned int)_mm_popcnt_u32(t); bl[z].value = t | 1U; } }
	double t1 = elapsed_clock_seconds(); sink = s;
	double word_ns = (t1 - t0) / (double)W;
	/* index insertion: subset-hash recurrence + append to a bucket of a table of hash_table_size buckets */
	unsigned int m = hash_table_size; uint32_t** sets = calloc(m, sizeof(uint32_t*)); unsigned int* cnt = calloc(m, sizeof(unsigned int)); unsigned int* cap = calloc(m, sizeof(unsigned int));
	unsigned int* hv = malloc(((size_t)1 << 12) * sizeof(unsigned int));
	t0 = elapsed_clock_seconds();
	size_t done = 0; unsigned int mfi = 0;
	while (done < R) {
		unsigned int items[12]; for (int i = 0; i < 12; i++) { x ^= x << 13; x ^= x >> 7; x ^= x << 17; items[i] = (unsigned int)(x % 50000U); }
		hv[0] = 1U % m;
		for (uint32_t mask = 1; mask < (1U << 12) - 1U; mask++) {
			unsigned int high = 31U - (unsigned int)__builtin_clz(mask);
			unsigned int key = (unsigned int)(((unsigned long)hv[mask ^ (1U << high)] * HASH_MULTIPLIER + items[high]) % m);
			hv[mask] = key;
			if (cnt[key] == cap[key]) { cap[key] = cap[key] ? cap[key]*2U : 4U; sets[key] = realloc(sets[key], cap[key]*sizeof(uint32_t)); }
			sets[key][cnt[key]++] = mfi;
		}
		mfi++; done += (1U << 12) - 2U;
	}
	t1 = elapsed_clock_seconds();
	double ref_ns = (t1 - t0) / (double)done;
	for (unsigned int i = 0; i < m; i++) free(sets[i]);
	free(sets); free(cnt); free(cap); free(hv); free(a); free(c); free(bl); (void)sink;
	printf("V3_CALIBRATION word_ns=%.4f ref_ns=%.4f ratio=%.2f\n", word_ns*1e9, ref_ns*1e9, ref_ns/word_ns);
	return ref_ns / word_ns;
}

static void v3_run(unsigned int min_support, Bti* b, unsigned int* total) {
	if (v3_ratio <= 0.0) { v3_online = 1; v3_ratio = 30.0; }
	v3_theta = min_support; v3_b = b;
	unsigned int n = uno_frecuentes->items_count;
	v3_depth_cap = n + 2U;
	v3_levels = calloc(v3_depth_cap, sizeof(V3Level));
	v3_dbuf = calloc(v3_depth_cap, sizeof(uint32_t*));
	v3_lm = calloc(v3_depth_cap + 1U, sizeof(MaximalList));
	if (n <= 512U) v3_bw = (n + 63U) / 64U;
	{ const char* e = getenv("V3_DENSE"); if (e) v3_dense_thr = atof(e); }
	v3_ovf = calloc(n + 2U, sizeof(MaximalList));
	v3_sorted = malloc((n+2U)*sizeof(uint32_t)); v3_sorted_items = malloc((n+2U)*sizeof(unsigned int)); v3_tmpranks = malloc((n+2U)*sizeof(uint32_t));
	uint32_t* head = malloc((n+2U)*sizeof(uint32_t));
	uint32_t* tail = malloc((n+1U)*sizeof(uint32_t));
	for (unsigned int i = 0; i < n; i++) tail[i] = i;
	v3_dfs(head, 0, NULL, transactions_count, tail, n, 0, total);
	free(head); free(tail);
}
/* =========================================================================================================== */

// Función principal para encontrar patrones frecuentes maximales
void find_maximal_frequent_patterns(unsigned int min_support, Bti* b) {
	const size_t depth_capacity = (size_t)uno_frecuentes->items_count + 1U;
	uint32_t* current_ranks = (uint32_t*) malloc(depth_capacity * sizeof(uint32_t));
	unsigned int* current_items = (unsigned int*) malloc(depth_capacity * sizeof(unsigned int));
	block_buffers = (BlockBuffer*) calloc(depth_capacity, sizeof(BlockBuffer));
	if (!current_ranks || !current_items || !block_buffers)
		fail_limit("Memory allocation failed while creating the DFS buffers.");
	if (maximality_mode == MAXIMALITY_INDEXED) {
		bloom = (v3_check == 8) ? (Bloom*)NULL : (Bloom*) calloc(hash_table_size, sizeof(Bloom));
		if (!bloom && v3_check != 8) fail_limit("Memory allocation failed while creating the subset-hash index.");
		subset_hash_scratch = (unsigned int*) malloc(((size_t)1U << index_subset_limit) * sizeof(unsigned int));
		if (!subset_hash_scratch) fail_limit("Memory allocation failed while creating the subset-hash scratch.");
	}

	maximal_list_count = uno_frecuentes->items_count + 1U;
	maximal_list = (MaximalList*) calloc(maximal_list_count, sizeof(MaximalList));
	if (!maximal_list) fail_limit("Memory allocation failed while creating MFI length lists.");

	unsigned int maximalTotal = 0;

	if (v3_enabled) v3_run(min_support, b, &maximalTotal);
	else find_maximal_frequent(b, current_ranks, current_items, 0, NULL, 0, min_support, 0, &maximalTotal);
	free(current_ranks);
	free(current_items);
	for (size_t d = 0; d < depth_capacity; d++) free(block_buffers[d].blocks);
	free(block_buffers);
	free(subset_hash_scratch);

	total_maximals_found = maximalTotal;
}

/* Buffered writer for MFI_CTOut.txt; produces exactly the bytes of the former
 * fprintf("%u -> "), fprintf("%u "), fprintf(": %u \n") sequence. */
static char output_buffer[1U << 20];
static size_t output_used;
static FILE* output_file;
static void output_flush(void) {
	if (output_used && fwrite(output_buffer, 1, output_used, output_file) != output_used)
		fail_limit("Failed while writing MFI_CTOut.txt.");
	output_used = 0;
}
static inline void output_raw(const char* text, size_t length) {
	if (output_used + length > sizeof(output_buffer)) output_flush();
	memcpy(output_buffer + output_used, text, length);
	output_used += length;
}
static inline void output_uint(unsigned int value) {
	char digits[12];
	int n = 0;
	do { digits[n++] = (char)('0' + value % 10U); value /= 10U; } while (value);
	if (output_used + (size_t)n > sizeof(output_buffer)) output_flush();
	while (n) output_buffer[output_used++] = digits[--n];
}

int main(int argc, char *argv[]) {
	double start_time = elapsed_clock_seconds();
	{ const char* e;
	  if ((e = getenv("V3"))) v3_enabled = atoi(e);
	  if ((e = getenv("V3_LOOKAHEAD"))) v3_lookahead = atoi(e);
	  if ((e = getenv("V3_CHECK"))) v3_check = atoi(e);
	  if ((e = getenv("V3_RULE"))) v8_rule = atoi(e);
	  if (!v3_enabled && !getenv("V3_CHECK")) v3_check = 0;
	  if ((e = getenv("V3_RATIO"))) v3_ratio = atof(e);
	  if ((e = getenv("V3_BUDGET"))) v3_budget = strtoull(e, NULL, 10); }
	if (argc < 3) {
        fprintf(stderr, "Usage: %s <filename> <min_support> [indexed|linear] [hash_bucket_count] [--cache cache_file] [--index-limit N]\n", argv[0]);
        return EXIT_FAILURE;
    }
	int mode_seen = 0;
	int buckets_seen = 0;
	for (int argi = 3; argi < argc; argi++) {
		if (strcmp(argv[argi], "--cache") == 0) {
			if (++argi >= argc || transaction_cache_path) {
				fprintf(stderr, "--cache requires exactly one cache-file path.\n");
				return EXIT_FAILURE;
			}
			transaction_cache_path = argv[argi];
		} else if (strcmp(argv[argi], "--index-limit") == 0) {
			char* limit_end = NULL;
			unsigned long requested_limit = (++argi < argc) ? strtoul(argv[argi], &limit_end, 10) : 0UL;
			if (argi >= argc || limit_end == argv[argi] || *limit_end != '\0' ||
			    requested_limit == 0 || requested_limit > MAX_INDEX_SUBSET_LIMIT) {
				fprintf(stderr, "--index-limit requires an integer between 1 and %u.\n", MAX_INDEX_SUBSET_LIMIT);
				return EXIT_FAILURE;
			}
			index_subset_limit = (unsigned int)requested_limit;
		} else if (!mode_seen && strcmp(argv[argi], "indexed") == 0) {
			maximality_mode = MAXIMALITY_INDEXED;
			mode_seen = 1;
		} else if (!mode_seen && strcmp(argv[argi], "linear") == 0) {
			maximality_mode = MAXIMALITY_LINEAR;
			mode_seen = 1;
		} else if (!buckets_seen) {
			char* bucket_end = NULL;
			unsigned long requested_buckets = strtoul(argv[argi], &bucket_end, 10);
			if (bucket_end == argv[argi] || *bucket_end != '\0' ||
			    requested_buckets == 0 || requested_buckets > UINT32_MAX) {
				fprintf(stderr, "Unknown argument or invalid hash bucket count: %s\n", argv[argi]);
				return EXIT_FAILURE;
			}
			hash_table_size = (unsigned int)requested_buckets;
			buckets_seen = 1;
		} else {
			fprintf(stderr, "Unexpected argument: %s\n", argv[argi]);
			return EXIT_FAILURE;
		}
	}
	if (buckets_seen && maximality_mode != MAXIMALITY_INDEXED) {
		fprintf(stderr, "Hash bucket count is only valid in indexed mode.\n");
		return EXIT_FAILURE;
	}

    Bti* b = (Bti*) calloc(1, sizeof(Bti));
    if (!b) fail_limit("Memory allocation failed while creating the vertical-matrix descriptor.");

    const char *filename = argv[1];
    char* support_end = NULL;
	long double min_support = strtold(argv[2], &support_end);

	if (support_end == argv[2] || *support_end != '\0' ||
		min_support < 0.0L || min_support > 1.0L) {
        fprintf(stderr, "Min support must be between 0 and 1\n");
        return EXIT_FAILURE;
    }

    FILE * ficheroSalida = 0;
    ficheroSalida = fopen("MFI_CTOut.txt", "w");
    if (!ficheroSalida) {
        perror("Error opening MFI_CTOut.txt");
        free(b);
        return EXIT_FAILURE;
    }

    if (v3_enabled && (v3_check == 1 || v3_check == 2 || v3_check == 4)) maximality_mode = MAXIMALITY_LINEAR;
    read_transactions(filename, min_support, b);
	double preprocessing_done = elapsed_clock_seconds();

    const unsigned int min_support_abs = absolute_min_support;

    /* Ejecutar la minería MFI-CT. */
    find_maximal_frequent_patterns(min_support_abs, b);
	double mining_done = elapsed_clock_seconds();

    // liberando espacio
    unsigned int id = 1;

    output_file = ficheroSalida;
    for(unsigned int i = 1; i < maximal_list_count; i++)
    {
	   for(unsigned int j = 0; j < maximal_list[i].count; j++)
	   {
		   const Itemset* maximal = &mfi_store[maximal_list[i].ids[j]];
		   if(maximal->size > 0)
		   {
		    	output_uint(id++);
		    	output_raw(" -> ", 4);
		    	const uint32_t* ranks = mfi_rank_arena + maximal->offset;
		    	for(uint32_t z = 0; z < maximal->size; z++) {
		    		output_uint(uno_frecuentes->items[ranks[z]]);
		    		output_raw(" ", 1);
		    	}
		    	output_raw(": ", 2);
		    	output_uint(maximal->sup);
		    	output_raw(" \n", 2);
    	   }
       }
    }
	output_flush();
	fflush(ficheroSalida);
	fclose(ficheroSalida);
	double measured_done = elapsed_clock_seconds();
	printf("Transactions processed: %u\n", transactions_count);
	printf("Absolute min support: %u\n", min_support_abs);
	printf("Unique items processed: %u\n", processed_unique_items);
	printf("Maximum item identifier: %u\n", maximum_item_identifier);
	printf("Frequent 1-items: %u\n", uno_frecuentes->items_count);
	printf("Total of Maximals %u\n", total_maximals_found);
	printf("INPUT_CACHE enabled=%d hit=%d path=%s\n",
	       transaction_cache_path ? 1 : 0,
	       transaction_cache_hit,
	       transaction_cache_path ? transaction_cache_path : "none");
	const double exact_test_reduction = index_metrics.linear_candidate_pool == 0 ? 0.0 :
		100.0 * (1.0 - (double)index_metrics.exact_subset_tests /
		              (double)index_metrics.linear_candidate_pool);
	const uint64_t index_memory_bytes = maximality_mode == MAXIMALITY_INDEXED ?
		(uint64_t)hash_table_size * sizeof(Bloom) +
		index_metrics.allocated_reference_slots * sizeof(uint32_t) : 0;
	printf("MAXIMALITY_METRICS mode=%s hash_multiplier=%u hash_buckets=%u queries=%" PRIu64
	       " accepted=%" PRIu64 " rejected=%" PRIu64
	       " empty_buckets=%" PRIu64
	       " nonempty_buckets=%" PRIu64
	       " bucket_refs_visited=%" PRIu64
	       " refs_skipped_by_length=%" PRIu64
	       " exact_subset_tests=%" PRIu64
	       " linear_candidate_pool=%" PRIu64
	       " exact_test_reduction_pct=%.6f"
	       " indexed_references=%" PRIu64
	       " allocated_reference_slots=%" PRIu64
	       " occupied_buckets=%" PRIu64
	       " index_subset_limit=%u"
	       " fully_indexed_mfis=%" PRIu64
	       " overflow_mfis=%" PRIu64
	       " overflow_queries=%" PRIu64
	       " overflow_candidates_visited=%" PRIu64
	       " overflow_exact_subset_tests=%" PRIu64
	       " index_memory_bytes=%" PRIu64
	       " max_bucket_size=%u max_depth=%u"
	       " query_time=%.9f construction_time=%.9f timers=%s\n",
	       maximality_mode == MAXIMALITY_INDEXED ? "indexed" : "linear",
	       HASH_MULTIPLIER,
	       maximality_mode == MAXIMALITY_INDEXED ? hash_table_size : 0,
	       index_metrics.queries,
	       index_metrics.accepted_candidates,
	       index_metrics.rejected_candidates,
	       index_metrics.empty_bucket_queries,
	       index_metrics.nonempty_bucket_queries,
	       index_metrics.bucket_references_visited,
	       index_metrics.references_skipped_by_length,
	       index_metrics.exact_subset_tests,
	       index_metrics.linear_candidate_pool,
	       exact_test_reduction,
	       index_metrics.indexed_references,
	       index_metrics.allocated_reference_slots,
	       index_metrics.nonempty_buckets,
	       index_subset_limit,
	       index_metrics.fully_indexed_mfis,
	       index_metrics.overflow_mfis,
	       index_metrics.overflow_queries,
	       index_metrics.overflow_candidates_visited,
	       index_metrics.overflow_exact_subset_tests,
	       index_memory_bytes,
	       index_metrics.max_queried_bucket_size,
	       index_metrics.max_depth_reached,
	       index_metrics.query_seconds,
	       index_metrics.construction_seconds,
	       MFICT_TIMERS ? "on" : "off");
	printf("Preprocessing time: %.6f seconds\n", preprocessing_done - start_time);
	printf("  Input parsing: %.6f seconds\n", input_parsing_seconds);
	printf("  Frequent-item setup: %.6f seconds\n", frequent_item_setup_seconds);
	printf("  Vertical-matrix construction: %.6f seconds\n", vertical_matrix_seconds);
	printf("  Other setup: %.6f seconds\n",
	       (preprocessing_done - start_time) - input_parsing_seconds -
	       frequent_item_setup_seconds - vertical_matrix_seconds);
#ifdef KEEP_ZERO_BLOCKS
	printf("SUPPORT_METRICS variant=keep_zero_blocks words_examined=%" PRIu64 " extensions=%" PRIu64 "\n", support_words_examined, support_extensions);
#else
	printf("SUPPORT_METRICS variant=positional words_examined=%" PRIu64 " extensions=%" PRIu64 "\n", support_words_examined, support_extensions);
#endif
	printf("V3_FOCUS scans=%" PRIu64 "\n", v3_focus_scans);
	if (v3_check >= 7) printf("V3_M7 indexed=%" PRIu64 " explore=%" PRIu64 " listed=%" PRIu64 " maxn=%u ref_ns=%.2f scan_ns=%.3f scan_samples=%.0f\n", v3_m7_idx, v3_m7_explore, v3_listed, v3_idx_maxn, v3_ins_refs > 0 ? 1e9*v3_ins_t/v3_ins_refs : -1.0, v3_scan_n > 0 ? 1e9*v3_scan_t/v3_scan_n : -1.0, v3_scan_n);
	printf("V3_DENSE thr=%.2f dense_nodes=%" PRIu64 "\n", v3_dense_thr, v3_dense_nodes);
	printf("V3_RATIO final=%.3f updates=%" PRIu64 " online=%d\n", v3_ratio, v3_ratio_updates, v3_online);
	printf("V3_METRICS enabled=%d lookahead=%d check=%d leaves=%" PRIu64 " hut_queries=%" PRIu64 " hut_prunes=%" PRIu64 " pep=%" PRIu64 " direct_used=%" PRIu64 " index_used=%" PRIu64 " direct_words=%" PRIu64 " ovf_tests=%" PRIu64 " refs=%" PRIu64 " fhut=%" PRIu64 "\n", v3_enabled, v3_lookahead, v3_check, v3_leaves, v3_hut_queries, v3_hut_prunes, v3_pep, v3_direct_used, v3_index_used, v3_direct_words, v3_ovf_tests, v3_refs, v3_fhut_hits);
	printf("Mining time: %.6f seconds\n", mining_done - preprocessing_done);
	printf("Output time: %.6f seconds\n", measured_done - mining_done);
	printf("Measured total time: %.6f seconds\n", measured_done - start_time);


	if (v3_check == 8) printf("V3_M8 table=%u cap=%u\n", bloom ? hash_table_size : 0U, v8_cap);
	if (bloom) {
		for (unsigned int i = 0; i < hash_table_size; i++)
			free(bloom[i].sets);
		free(bloom);
	}


    free(uno_frecuentes->items);
    free(uno_frecuentes->items_support);
    free(uno_frecuentes->map1_N);
    free(uno_frecuentes);

    free(b->bti_data);
    free(b->bti);
    free(b);

	for (unsigned int i = 0; i < maximal_list_count; i++)
		free(maximal_list[i].ids);
	free(mfi_store);
	free(mfi_rank_arena);
	free(maximal_list);
	double cleanup_done = elapsed_clock_seconds();
	printf("Cleanup time (excluded): %.6f seconds\n", cleanup_done - measured_done);


    return EXIT_SUCCESS;
}
