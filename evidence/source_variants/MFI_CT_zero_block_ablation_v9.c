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
 * Hybrid long-MFI, word-width, and zero-block ablation revision (v9)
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
#include <limits.h>
#include <time.h>
#include <sys/types.h>
#include <nmmintrin.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define INDEX_SUBSET_LIMIT 15U        // Full subset indexing is bounded independently of DFS depth.
#define MAX_UNIQUE_ITEMS 6000000	    		// Máxima cantidad de ítems, por defecto.
#define MAX_TRANSACTIONS 2000000			// Máxima cantidad de transacciones, por defecto.
#define DEFAULT_HASH_TABLE_SIZE 1000000U // Default subset-hash bucket count (m).
#define HASH_MULTIPLIER 19U              // Polynomial-hash multiplier (a).

/*
 * Compile-time support-word ablation.
 *
 * Build with -DBITMAP_WORD_BITS=32 or -DBITMAP_WORD_BITS=64.  This changes
 * only the vertical support bitmap and propagated positional block values;
 * item identifiers, supports, itemset storage, DFS, pruning, and maximality
 * checking retain their original types and behavior.
 */
#ifndef BITMAP_WORD_BITS
#define BITMAP_WORD_BITS 32
#endif

/* Compile with 0 for MFI-CT positional contraction and 1 for the controlled
 * baseline that keeps zero-valued words in propagated DFS states. */
#ifndef STORE_ZERO_BLOCKS
#define STORE_ZERO_BLOCKS 0
#endif

#if STORE_ZERO_BLOCKS != 0 && STORE_ZERO_BLOCKS != 1
#error "STORE_ZERO_BLOCKS must be 0 or 1"
#endif

#if BITMAP_WORD_BITS == 32
typedef uint32_t bitmap_word_t;
#define BITMAP_WORD_ONE UINT32_C(1)
#elif BITMAP_WORD_BITS == 64
typedef uint64_t bitmap_word_t;
#define BITMAP_WORD_ONE UINT64_C(1)
#else
#error "BITMAP_WORD_BITS must be 32 or 64"
#endif

_Static_assert(sizeof(bitmap_word_t) * CHAR_BIT == BITMAP_WORD_BITS,
               "bitmap_word_t width does not match BITMAP_WORD_BITS");

static inline unsigned int bitmap_popcount(bitmap_word_t word) {
#if BITMAP_WORD_BITS == 32
    return (unsigned int)__builtin_popcount((uint32_t)word);
#else
    return (unsigned int)__builtin_popcountll((uint64_t)word);
#endif
}



// Definición de la estructura Itemset
typedef struct {
	unsigned int* items;
    unsigned int sup;
    uint32_t size;
} Itemset;

//Definición de la estructura MaximalList
typedef struct {
    Itemset** sets;
    unsigned int count;
    unsigned int capacity;
} MaximalList;

//Definición de la estructura Bloom
typedef struct {
    Itemset** sets;
    unsigned int sets_count;
    char flat;
} Bloom;

// Definición de la estructura Matriz Binaria
typedef struct
{
   bitmap_word_t* bti_data;
   bitmap_word_t** bti;
   unsigned int btiCountRow;
   unsigned int btiCountColumns;
   unsigned int btiItemsCountLastRow;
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
   bitmap_word_t value;
   unsigned int number;
} Block;



typedef struct {
    Block* blocks;
    unsigned int count;
} BlockList;



UnoFrecuentes* uno_frecuentes;
MaximalList* maximal_list;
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
uint64_t support_words_examined;
uint64_t generated_nonzero_words;
uint64_t propagated_words_stored;
uint64_t propagated_zero_words_stored;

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
                b->bti[mapped - 1][transaction / BITMAP_WORD_BITS] |=
                    BITMAP_WORD_ONE << (transaction % BITMAP_WORD_BITS);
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

// Lee el conjunto de datos desde un fichero de nombre "fileName".
// Primera pasada: cuenta soportes sin conservar las transacciones en RAM.
void read_transactions(const char* fileName, long double min_support, Bti* b) {
    double input_start = elapsed_clock_seconds();
    FILE* file = fopen(fileName, "r");
    if (!file) {
        perror("Error abriendo el fichero");
        exit(EXIT_FAILURE);
    }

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
        fclose(file);
        exit(EXIT_FAILURE);
    }

    char* buffer = NULL;
    size_t buffer_capacity = 0;
    ssize_t line_length;
    unsigned int max_item = 0;
    unsigned int max_support = 0;

    transactions_count = 0;

    while ((line_length = getline(&buffer, &buffer_capacity, file)) != -1) {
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
		while ((parse_status = next_item_id(&ptr, &item)) == 1) {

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
            unique_supports[item]++;
            if (unique_supports[item] > max_support) {
                max_support = unique_supports[item];
            }

		}
		if (parse_status < 0) {
			fprintf(stderr, "Error de formato o ítem fuera de rango en la transacción %u.\n",
			        transactions_count + 1);
			free(buffer);
			fclose(file);
			exit(EXIT_FAILURE);
		}
		transactions_count++;
    }

    free(buffer);
    fclose(file);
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

    for (unsigned int i = min_support_abs; i <= max_support; i++) {
        support_inv[i] = (unsigned int*) malloc(100 * sizeof(unsigned int));
        if (!support_inv[i]) {
            fprintf(stderr, "Error: memoria insuficiente para support_inv[%u].\n", i);
            exit(EXIT_FAILURE);
        }
        support_inv_size[i] = 100;
    }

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

    b->btiItemsCountLastRow = transactions_count % BITMAP_WORD_BITS;
    b->btiCountRow = (b->btiItemsCountLastRow == 0)
                         ? transactions_count / BITMAP_WORD_BITS
                         : transactions_count / BITMAP_WORD_BITS + 1;
    b->btiCountColumns = uno_frecuentes->items_count;

    const size_t total_words =
        (size_t) b->btiCountColumns * (size_t) b->btiCountRow;
    b->bti_data = (bitmap_word_t*) calloc(total_words, sizeof(bitmap_word_t));
    b->bti = (bitmap_word_t**) malloc(
        b->btiCountColumns * sizeof(bitmap_word_t*));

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

// Verifica si un conjunto es subconjunto de otro
int is_subset(const unsigned int* subset, unsigned int subset_count,
              const unsigned int* superset, unsigned int superset_count) {
	unsigned int subset_pos = 0U;
	unsigned int superset_pos = 0U;

	if (subset_count > superset_count)
		return 0;

	/* Both arrays follow the frequent-item order encoded by map1_N. */
	while (subset_pos < subset_count && superset_pos < superset_count) {
		const unsigned int subset_rank = uno_frecuentes->map1_N[subset[subset_pos]];
		const unsigned int superset_rank = uno_frecuentes->map1_N[superset[superset_pos]];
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


// Verifica si un conjunto es maximal
int is_maximal(const unsigned int* itemset, unsigned int itemset_count) {
	double query_start = elapsed_clock_seconds();
	unsigned long int h = 1;
	unsigned int seed = HASH_MULTIPLIER;
	unsigned int key;
	index_metrics.queries++;
	for (unsigned int length = itemset_count + 1U; length < maximal_list_count; length++)
		index_metrics.linear_candidate_pool += maximal_list[length].count;

	if (maximality_mode == MAXIMALITY_LINEAR) {
		for (unsigned int length = itemset_count + 1U; length < maximal_list_count; length++) {
			for (unsigned int j = 0; j < maximal_list[length].count; j++) {
				index_metrics.exact_subset_tests++;
				if (is_subset(itemset, itemset_count,
				              maximal_list[length].sets[j]->items,
				              maximal_list[length].sets[j]->size)) {
					index_metrics.rejected_candidates++;
					index_metrics.query_seconds += elapsed_clock_seconds() - query_start;
					return 0;
				}
			}
		}
		index_metrics.accepted_candidates++;
		index_metrics.query_seconds += elapsed_clock_seconds() - query_start;
		return 1;
	}

	for (unsigned int i = 0; i < itemset_count; i++)
	    h = ((h * seed) + itemset[i]) % hash_table_size;

	key = (unsigned int)h;

	if(bloom[key].flat == 0) {
		index_metrics.empty_bucket_queries++;
	} else {
		index_metrics.nonempty_bucket_queries++;
		if (bloom[key].sets_count > index_metrics.max_queried_bucket_size)
			index_metrics.max_queried_bucket_size = bloom[key].sets_count;

		for(unsigned int j = 0; j < bloom[key].sets_count; j++) {
			index_metrics.bucket_references_visited++;
			if (bloom[key].sets[j]->size > itemset_count) {
				index_metrics.exact_subset_tests++;
				if (is_subset(itemset, itemset_count,
				              bloom[key].sets[j]->items, bloom[key].sets[j]->size)) {
					index_metrics.rejected_candidates++;
					index_metrics.query_seconds += elapsed_clock_seconds() - query_start;
					return 0;
				}
			} else {
				index_metrics.references_skipped_by_length++;
			}
		}
	}

	/* MFIs longer than INDEX_SUBSET_LIMIT are deliberately not expanded into
	 * all 2^|M| subsets.  They are checked exactly here, preserving retrieval
	 * completeness without exponential index construction. */
	if (index_metrics.overflow_mfis > 0U) {
		unsigned int first_length = itemset_count + 1U;
		if (first_length <= INDEX_SUBSET_LIMIT)
			first_length = INDEX_SUBSET_LIMIT + 1U;
		if (first_length < maximal_list_count) {
			index_metrics.overflow_queries++;
			for (unsigned int length = first_length; length < maximal_list_count; length++) {
				for (unsigned int j = 0; j < maximal_list[length].count; j++) {
					Itemset* candidate = maximal_list[length].sets[j];
					index_metrics.overflow_candidates_visited++;
					index_metrics.overflow_exact_subset_tests++;
					index_metrics.exact_subset_tests++;
					if (is_subset(itemset, itemset_count,
					              candidate->items, candidate->size)) {
						index_metrics.rejected_candidates++;
						index_metrics.query_seconds += elapsed_clock_seconds() - query_start;
						return 0;
					}
				}
			}
		}
	}
	index_metrics.accepted_candidates++;
	index_metrics.query_seconds += elapsed_clock_seconds() - query_start;
	return 1;
}

// Función recursiva para encontrar patrones frecuentes maximales
void find_maximal_frequent(Bti* b, unsigned int* current_itemset, int current_count, BlockList* current_block, int start,
		unsigned int min_support, unsigned int current_support, unsigned int transaction_count, unsigned int* maximal_total) {

	BlockList new_block = {NULL, 0};
	bitmap_word_t temp;
	unsigned int new_support = 0;
	unsigned int tail_pruning = 0;
	if ((unsigned int)current_count > index_metrics.max_depth_reached)
		index_metrics.max_depth_reached = (unsigned int)current_count;

	// Explorar extensiones del conjunto actual
    int has_frequent_superset = 0;

    for (int i = start; !tail_pruning && (i < (int)uno_frecuentes->items_count); i++)
    {
    	current_itemset[current_count] = uno_frecuentes->items[i];

        // calcular el soporte y crear el nuevo block
        new_support = 0;
        if((current_count + 1) == 1)
        {
        	new_support = uno_frecuentes->items_support[i];
        } else if((current_count + 1) == 2)
               {
	        	       new_block.blocks = malloc((size_t)b->btiCountRow * sizeof(Block));
        	       if (!new_block.blocks && b->btiCountRow > 0U)
        	       	fail_limit("Memory allocation failed while creating a block list.");
        	       unsigned int total_blocks = 0;

       	    	   for(unsigned int z = 0; z < b->btiCountRow; z++)
       	    	   {
        	           temp = b->bti[uno_frecuentes->map1_N[current_itemset[0]] - 1][z] & b->bti[uno_frecuentes->map1_N[current_itemset[1]] - 1][z];
	        	   support_words_examined++;
	        	   if(temp > 0)
	        	       generated_nonzero_words++;
	        	   new_support += bitmap_popcount(temp);
	        	   if(STORE_ZERO_BLOCKS || temp > 0)
	        	   {
	        		   new_block.blocks[total_blocks] = (Block){temp, z};
	        		   total_blocks++;
	        		   propagated_words_stored++;
	        		   if(temp == 0) propagated_zero_words_stored++;
	        	   }
        	       }

       	    	   new_block.count = total_blocks;
               }
               else
               {
	            	   new_block.blocks = malloc((size_t)current_block->count * sizeof(Block));
            	   if (!new_block.blocks && current_block->count > 0U)
            	   	fail_limit("Memory allocation failed while creating a block list.");
            	   unsigned int valid_count = 0;

	       for(unsigned int z = 0; z < current_block->count; z++ )
                   {
	        	   temp = current_block->blocks[z].value & b->bti[uno_frecuentes->map1_N[current_itemset[current_count]] - 1][current_block->blocks[z].number];
	        	   support_words_examined++;
	        	   if(temp > 0)
	        	       generated_nonzero_words++;
	                	   new_support += bitmap_popcount(temp);
	        	   if(STORE_ZERO_BLOCKS || temp > 0)
	        	   {
	        	       new_block.blocks[valid_count] = (Block){temp, current_block->blocks[z].number};
	        	       valid_count++;
	        	       propagated_words_stored++;
	        	       if(temp == 0) propagated_zero_words_stored++;
	        	   }
                   }
        	       new_block.count = valid_count;
                }
        // calcular el soporte y crear el nuevo block

        if (new_support >= min_support)
        {
        	if(new_support == current_support)
         		tail_pruning  = 1;


            has_frequent_superset = 1; // Tiene un superconjunto frecuente
            find_maximal_frequent(b, current_itemset, current_count + 1, &new_block, i + 1, min_support, new_support, transaction_count, maximal_total);
            if(new_block.blocks != 0)
            	free(new_block.blocks);
        }
        else if(new_block.blocks != 0)
        	free(new_block.blocks);
    }

    // Si no tiene superconjuntos frecuentes, verificar si es maximal
    /* The empty set is not reported as an MFI when no frequent 1-item exists. */
    if (current_count > 0 && !has_frequent_superset &&
        is_maximal(current_itemset, (unsigned int)current_count)) {
        {
			MaximalList* target_list = &maximal_list[current_count];
			if (target_list->count == target_list->capacity) {
				if (target_list->capacity > UINT32_MAX / 2U)
					fail_limit("MFI-list capacity overflow.");
				unsigned int new_capacity = target_list->capacity ? target_list->capacity * 2U : 16U;
				Itemset** grown = (Itemset**) realloc(
					target_list->sets, (size_t)new_capacity * sizeof(Itemset*));
				if (!grown) fail_limit("Memory allocation failed while growing an MFI list.");
				target_list->sets = grown;
				target_list->capacity = new_capacity;
			}
			Itemset* new_maximal = (Itemset*) calloc(1, sizeof(Itemset));
			if (!new_maximal) fail_limit("Memory allocation failed while storing an MFI.");
			new_maximal->items = (unsigned int*) malloc(
				(size_t)current_count * sizeof(unsigned int));
			if (!new_maximal->items)
				fail_limit("Memory allocation failed while storing MFI items.");
			memcpy(new_maximal->items, current_itemset,
			       (size_t)current_count * sizeof(unsigned int));
			new_maximal->size = (uint32_t)current_count;
			new_maximal->sup = current_support;
			target_list->sets[target_list->count] = new_maximal;
			if (*maximal_total == UINT32_MAX)
				fail_limit("Total MFI counter overflow.");
			(*maximal_total)++;


			if (maximality_mode == MAXIMALITY_INDEXED &&
			    (unsigned int)current_count <= INDEX_SUBSET_LIMIT) {
			double construction_start = elapsed_clock_seconds();
			const uint32_t subset_count = 1U << (unsigned int)current_count;
			for (uint32_t mask = 1U; mask < subset_count - 1U; mask++) {
				unsigned long int h = 1UL;
				for (int pos = 0; pos < current_count; pos++) {
					if (mask & (1U << (unsigned int)pos))
						h = ((h * HASH_MULTIPLIER) + current_itemset[pos]) % hash_table_size;
				}
				const unsigned int key = (unsigned int)h;
				if (!bloom[key].flat) {
					bloom[key].flat = 1;
					index_metrics.nonempty_buckets++;
				}
				if (bloom[key].sets_count % 100U == 0U) {
					if (bloom[key].sets_count > UINT32_MAX - 100U)
						fail_limit("Index-bucket capacity overflow.");
					Itemset** grown = (Itemset**) realloc(
						bloom[key].sets,
						(size_t)(bloom[key].sets_count + 100U) * sizeof(Itemset*));
					if (!grown) fail_limit("Memory allocation failed while growing an index bucket.");
					bloom[key].sets = grown;
					index_metrics.allocated_reference_slots += 100U;
				}
				bloom[key].sets[bloom[key].sets_count++] = new_maximal;
				index_metrics.indexed_references++;
			}
			index_metrics.fully_indexed_mfis++;
			index_metrics.construction_seconds += elapsed_clock_seconds() - construction_start;
			} else if (maximality_mode == MAXIMALITY_INDEXED) {
				index_metrics.overflow_mfis++;
			}

			target_list->count++;
        }
    }
}


// Función principal para encontrar patrones frecuentes maximales
void find_maximal_frequent_patterns(unsigned int min_support, Bti* b, unsigned int transaction_count) {
	unsigned int* current_itemset = (unsigned int*) malloc(
		(size_t)uno_frecuentes->items_count * sizeof(unsigned int));
	if (!current_itemset && uno_frecuentes->items_count > 0)
		fail_limit("Memory allocation failed while creating the DFS itemset buffer.");
    if (maximality_mode == MAXIMALITY_INDEXED) {
        bloom = (Bloom*) calloc(hash_table_size, sizeof(Bloom));
        if (!bloom) fail_limit("Memory allocation failed while creating the subset-hash index.");
    }

    maximal_list_count = uno_frecuentes->items_count + 1U;
    maximal_list = (MaximalList*) calloc(maximal_list_count, sizeof(MaximalList));
    if (!maximal_list) fail_limit("Memory allocation failed while creating MFI length lists.");

    unsigned int maximalTotal = 0;

    find_maximal_frequent(b, current_itemset, 0, 0, 0, min_support, 0, transaction_count, &maximalTotal);
	free(current_itemset);

	total_maximals_found = maximalTotal;
}

int main(int argc, char *argv[]) {
	double start_time = elapsed_clock_seconds();
	if (argc < 3 || argc > 5) {
        fprintf(stderr, "Usage: %s <filename> <min_support> [indexed|linear] [hash_bucket_count]\n", argv[0]);
        return EXIT_FAILURE;
    }
	if (argc >= 4) {
		if (strcmp(argv[3], "indexed") == 0)
			maximality_mode = MAXIMALITY_INDEXED;
		else if (strcmp(argv[3], "linear") == 0)
			maximality_mode = MAXIMALITY_LINEAR;
		else {
			fprintf(stderr, "Maximality mode must be 'indexed' or 'linear'.\n");
			return EXIT_FAILURE;
		}
	}
	if (argc == 5) {
		char *bucket_end = NULL;
		unsigned long requested_buckets = strtoul(argv[4], &bucket_end, 10);
		if (bucket_end == argv[4] || *bucket_end != '\0' ||
			requested_buckets == 0 || requested_buckets > UINT32_MAX) {
			fprintf(stderr, "Hash bucket count must be an integer in [1, %lu].\n",
			        (unsigned long)UINT32_MAX);
			return EXIT_FAILURE;
		}
		if (maximality_mode != MAXIMALITY_INDEXED) {
			fprintf(stderr, "Hash bucket count is only valid in indexed mode.\n");
			return EXIT_FAILURE;
		}
		hash_table_size = (unsigned int)requested_buckets;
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

    read_transactions(filename, min_support, b);
	double preprocessing_done = elapsed_clock_seconds();

    const unsigned int min_support_abs = absolute_min_support;

    /* Ejecutar la minería MFI-CT. */
    find_maximal_frequent_patterns(min_support_abs, b, transactions_count);
	double mining_done = elapsed_clock_seconds();

    // liberando espacio
    unsigned int id = 1;

    for(unsigned int i = 1; i < maximal_list_count; i++)
    {
	   for(unsigned int j = 0; j < maximal_list[i].count; j++)
	   {
		   Itemset* maximal = maximal_list[i].sets[j];
		   if(maximal->size > 0)
		   {
		    	fprintf(ficheroSalida, "%u -> ", id++);
		    	for(uint32_t z = 0; z < maximal->size; z++)
		    		fprintf(ficheroSalida, "%u ", maximal->items[z]);
		    	fprintf(ficheroSalida, ": %u \n", maximal->sup);

    	   }
       }

    }
	fflush(ficheroSalida);
	fclose(ficheroSalida);
	double measured_done = elapsed_clock_seconds();
	printf("Transactions processed: %u\n", transactions_count);
	printf("Absolute min support: %u\n", min_support_abs);
	printf("Unique items processed: %u\n", processed_unique_items);
	printf("Maximum item identifier: %u\n", maximum_item_identifier);
	printf("Frequent 1-items: %u\n", uno_frecuentes->items_count);
	printf("Total of Maximals %u\n", total_maximals_found);
	const uint64_t vertical_bitmap_words =
		(uint64_t)b->btiCountColumns * (uint64_t)b->btiCountRow;
	const uint64_t vertical_bitmap_bytes =
		vertical_bitmap_words * (uint64_t)sizeof(bitmap_word_t);
	printf("SUPPORT_REPRESENTATION bitmap_word_bits=%u bitmap_word_bytes=%zu"
	       " vertical_words=%" PRIu64 " vertical_bitmap_bytes=%" PRIu64
	       " positional_block_bytes=%zu store_zero_blocks=%u\n",
	       BITMAP_WORD_BITS,
	       sizeof(bitmap_word_t),
	       vertical_bitmap_words,
	       vertical_bitmap_bytes,
	       sizeof(Block),
	       STORE_ZERO_BLOCKS);
	printf("ZERO_BLOCK_METRICS support_words_examined=%" PRIu64
	       " generated_nonzero_words=%" PRIu64
	       " propagated_words_stored=%" PRIu64
	       " propagated_zero_words_stored=%" PRIu64 "\n",
	       support_words_examined,
	       generated_nonzero_words,
	       propagated_words_stored,
	       propagated_zero_words_stored);
	const double exact_test_reduction = index_metrics.linear_candidate_pool == 0 ? 0.0 :
		100.0 * (1.0 - (double)index_metrics.exact_subset_tests /
		              (double)index_metrics.linear_candidate_pool);
	const uint64_t index_memory_bytes = maximality_mode == MAXIMALITY_INDEXED ?
		(uint64_t)hash_table_size * sizeof(Bloom) +
		index_metrics.allocated_reference_slots * sizeof(Itemset*) : 0;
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
	       " query_time=%.9f construction_time=%.9f\n",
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
	       INDEX_SUBSET_LIMIT,
	       index_metrics.fully_indexed_mfis,
	       index_metrics.overflow_mfis,
	       index_metrics.overflow_queries,
	       index_metrics.overflow_candidates_visited,
	       index_metrics.overflow_exact_subset_tests,
	       index_memory_bytes,
	       index_metrics.max_queried_bucket_size,
	       index_metrics.max_depth_reached,
	       index_metrics.query_seconds,
	       index_metrics.construction_seconds);
	printf("Preprocessing time: %.6f seconds\n", preprocessing_done - start_time);
	printf("  Input parsing: %.6f seconds\n", input_parsing_seconds);
	printf("  Frequent-item setup: %.6f seconds\n", frequent_item_setup_seconds);
	printf("  Vertical-matrix construction: %.6f seconds\n", vertical_matrix_seconds);
	printf("  Other setup: %.6f seconds\n",
	       (preprocessing_done - start_time) - input_parsing_seconds -
	       frequent_item_setup_seconds - vertical_matrix_seconds);
	printf("Mining time: %.6f seconds\n", mining_done - preprocessing_done);
	printf("Output time: %.6f seconds\n", measured_done - mining_done);
	printf("Measured total time: %.6f seconds\n", measured_done - start_time);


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

	for (unsigned int i = 0; i < maximal_list_count; i++) {
		for (unsigned int j = 0; j < maximal_list[i].count; j++) {
			free(maximal_list[i].sets[j]->items);
			free(maximal_list[i].sets[j]);
		}
		free(maximal_list[i].sets);
	}
	free(maximal_list);
	double cleanup_done = elapsed_clock_seconds();
	printf("Cleanup time (excluded): %.6f seconds\n", cleanup_done - measured_done);


    return EXIT_SUCCESS;
}
