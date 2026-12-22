#ifndef INDEX_H
#define INDEX_H

#include "pager.h"
#include "btree.h"

#define INDEX_VERSION 1
#define INDEX_MAGIC 0x4D594958u

struct index_header {
    uint32_t magic;
    uint32_t version;
    uint32_t root_page_id;
};

struct index {
    struct pager pager;
    uint32_t root_page_id;
};

enum index_status {
    INDEX_OK = 0,
    INDEX_NOT_FOUND,
    INDEX_ERROR,
    INDEX_DUPLICATE,
    INDEX_FULL
};

// Only writes result when the entry is found.
enum index_status index_find(struct index *index, uint32_t user_id,
                             struct index_entry *result);

// Splits propagate upward until a parent has room or a new root is created.
enum index_status index_insert(struct index *index, struct index_entry entry);

int initialize_index(const char *filename);

int open_index(struct index *index, const char *filename);

int close_index(struct index *index);

#endif
