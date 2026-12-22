#include "btree.h"
#include <string.h>

uint32_t internal_child_index(const struct internal_node *node, uint32_t user_id) {
    uint32_t low = 0;
    uint32_t high = node->header.key_count;

    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (node->keys[mid] <= user_id) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }

    return low;
}

enum internal_insert_status internal_insert(
    struct internal_node *node, uint32_t separator, uint32_t right_page_id
) {
    uint32_t count = node->header.key_count;
    if (node->header.node_type != NODE_INTERNAL || count > MAX_KEYS ||
        right_page_id == INVALID_PAGE_ID) {
        return INTERNAL_INSERT_ERROR;
    }

    uint32_t pos = internal_child_index(node, separator);
    if (pos > 0 && node->keys[pos - 1] == separator) {
        return INTERNAL_INSERT_DUPLICATE;
    }
    if (node->children[pos] == INVALID_PAGE_ID || node->children[pos] == right_page_id) {
        return INTERNAL_INSERT_ERROR;
    }
    if (count == MAX_KEYS) {
        return INTERNAL_INSERT_FULL;
    }

    if (pos < count) {
        size_t bytes = (count - pos) * sizeof(uint32_t);
        memmove(node->keys + pos + 1, node->keys + pos, bytes);
        memmove(node->children + pos + 2, node->children + pos + 1, bytes);
    }
    node->keys[pos] = separator;
    node->children[pos + 1] = right_page_id;
    node->header.key_count++;
    return INTERNAL_INSERT_OK;
}

enum internal_insert_status internal_split_insert(
    struct internal_node *left, struct internal_node *right,
    uint32_t separator, uint32_t right_child_id, uint32_t *promoted
) {
    if (left == right || left->header.key_count != MAX_KEYS || !promoted) {
        return INTERNAL_INSERT_ERROR;
    }

    // A full node lets internal_insert validate the request without writing.
    enum internal_insert_status status = internal_insert(left, separator, right_child_id);
    if (status != INTERNAL_INSERT_FULL) {
        return status;
    }

    uint32_t keys[MAX_KEYS + 1], children[MAX_KEYS + 2];
    uint32_t pos = internal_child_index(left, separator);
    size_t tail = (MAX_KEYS - pos) * sizeof(uint32_t);
    memcpy(keys, left->keys, pos * sizeof(uint32_t));
    keys[pos] = separator;
    memcpy(keys + pos + 1, left->keys + pos, tail);
    memcpy(children, left->children, (pos + 1) * sizeof(uint32_t));
    children[pos + 1] = right_child_id;
    memcpy(children + pos + 2, left->children + pos + 1, tail);

    uint32_t mid = (MAX_KEYS + 1) / 2;
    uint32_t right_count = MAX_KEYS - mid;
    *promoted = keys[mid];
    left->header.key_count = mid;
    memcpy(left->keys, keys, mid * sizeof(uint32_t));
    memcpy(left->children, children, (mid + 1) * sizeof(uint32_t));

    *right = (struct internal_node){.header = {NODE_INTERNAL, right_count}};
    memcpy(right->keys, keys + mid + 1, right_count * sizeof(uint32_t));
    memcpy(right->children, children + mid + 1, (right_count + 1) * sizeof(uint32_t));
    return INTERNAL_INSERT_OK;
}

uint32_t leaf_lower_bound(const struct leaf_node *leaf, uint32_t user_id) {
    uint32_t low = 0;
    uint32_t high = leaf->header.key_count;

    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (leaf->entries[mid].user_id < user_id) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }

    return low;
}

enum leaf_insert_status leaf_insert(struct leaf_node *leaf, struct index_entry entry) {
    uint32_t count = leaf->header.key_count;
    if (leaf->header.node_type != NODE_LEAF || count > MAX_ENTRIES) {
        return LEAF_INSERT_ERROR;
    }

    uint32_t pos = leaf_lower_bound(leaf, entry.user_id);
    if (pos < count && leaf->entries[pos].user_id == entry.user_id) {
        return LEAF_INSERT_DUPLICATE;
    }
    if (count == MAX_ENTRIES) {
        return LEAF_INSERT_FULL;
    }

    if (pos < count) {
        memmove(&leaf->entries[pos + 1], &leaf->entries[pos],
                (count - pos) * sizeof(entry));
    }
    leaf->entries[pos] = entry;
    leaf->header.key_count++;
    return LEAF_INSERT_OK;
}

enum leaf_insert_status leaf_split_insert(
    struct leaf_node *left, struct leaf_node *right, uint32_t right_page_id,
    struct index_entry entry, uint32_t *separator
) {
    if (left == right || left->header.node_type != NODE_LEAF ||
        left->header.key_count != MAX_ENTRIES || right_page_id == INVALID_PAGE_ID ||
        right_page_id == left->next_leaf) {
        return LEAF_INSERT_ERROR;
    }

    uint32_t pos = leaf_lower_bound(left, entry.user_id);
    if (pos < MAX_ENTRIES && left->entries[pos].user_id == entry.user_id) {
        return LEAF_INSERT_DUPLICATE;
    }

    // Merge in scratch space so the full leaf never overflows.
    struct index_entry merged[MAX_ENTRIES + 1];
    memcpy(merged, left->entries, pos * sizeof(entry));
    merged[pos] = entry;
    memcpy(merged + pos + 1, left->entries + pos, (MAX_ENTRIES - pos) * sizeof(entry));

    uint32_t mid = (MAX_ENTRIES + 1) / 2;
    *right = (struct leaf_node){
        .header = {NODE_LEAF, MAX_ENTRIES + 1 - mid},
        .next_leaf = left->next_leaf
    };
    memcpy(right->entries, merged + mid, right->header.key_count * sizeof(entry));
    memcpy(left->entries, merged, mid * sizeof(entry));
    left->header.key_count = mid;
    left->next_leaf = right_page_id;
    *separator = right->entries[0].user_id;
    return LEAF_INSERT_OK;
}
