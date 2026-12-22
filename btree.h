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

// Return the children[] index. Each separator is the minimum ID to its right.
uint32_t internal_child_index(const struct internal_node *node, uint32_t user_id);

enum internal_insert_status {
    INTERNAL_INSERT_OK = 0,
    INTERNAL_INSERT_DUPLICATE,
    INTERNAL_INSERT_FULL,
    INTERNAL_INSERT_ERROR
};

// The split child stays on the left. Initialize children[0] before the first insert.
enum internal_insert_status internal_insert(
    struct internal_node *node, uint32_t separator, uint32_t right_page_id
);

// Insert a child into a full node. The middle key moves up to the parent.
enum internal_insert_status internal_split_insert(
    struct internal_node *left, struct internal_node *right,
    uint32_t separator, uint32_t right_child_id, uint32_t *promoted
);

// For a sorted leaf, return the first position with ID >= user_id, or key_count.
uint32_t leaf_lower_bound(const struct leaf_node *leaf, uint32_t user_id);

enum leaf_insert_status {
    LEAF_INSERT_OK = 0,
    LEAF_INSERT_DUPLICATE,
    LEAF_INSERT_FULL,
    LEAF_INSERT_ERROR
};

enum leaf_insert_status leaf_insert(struct leaf_node *leaf, struct index_entry entry);

// Split a full leaf into two, inserting entry and returning the first right key.
// The caller supplies a fresh page ID for right and persists both leaves.
enum leaf_insert_status leaf_split_insert(
    struct leaf_node *left, struct leaf_node *right, uint32_t right_page_id,
    struct index_entry entry, uint32_t *separator
);

// Enforcing invariants - a condition that must always be true for system to operate
_Static_assert(sizeof(struct internal_node) <= PAGE_SIZE,
                "Internal node exceeds page size");

_Static_assert(sizeof(struct leaf_node) <= PAGE_SIZE,
                "Leaf node exceeds page size");

#endif
