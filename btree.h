#ifndef BTREE_H
#define BTREE_H

#include "storage_format.h"
#include <stdint.h>

#define MAX_KEYS \
    ((PAGE_SIZE - sizeof(struct node_header) - sizeof(uint32_t)) \
    / (sizeof(uint32_t) + sizeof(uint32_t)))

#define MAX_ENTRIES \
    ((PAGE_SIZE - sizeof(struct node_header) - sizeof(uint32_t)) \
    / sizeof(struct index_entry))

#define INVALID_PAGE_ID 0

enum node_type {
    NODE_INTERNAL = 1,
    NODE_LEAF = 2
};

struct node_header {
    uint32_t node_type;
    uint32_t key_count;
};

struct internal_node {
    struct node_header header;
    uint32_t keys[MAX_KEYS];
    uint32_t children[MAX_KEYS + 1];
};

struct index_entry {
    uint32_t user_id;
    uint32_t page_id;
    uint32_t slot_index;
};

struct leaf_node {
    struct node_header header;
    uint32_t next_leaf;
    struct index_entry entries[MAX_ENTRIES];
};

// Enforcing invariants - a condition that must always be true for system to operate
_Static_assert(sizeof(struct internal_node) <= PAGE_SIZE,
                "Internal node exceeds page size");

_Static_assert(sizeof(struct leaf_node) <= PAGE_SIZE,
                "Leaf node exceeds page size");

#endif