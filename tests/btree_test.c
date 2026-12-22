#include "../btree.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_leaf_insert(void) {
    struct leaf_node leaf = {.header.node_type = NODE_LEAF, .next_leaf = 7};
    struct index_entry entries[] = {{2, 12, 22}, {0, 10, 20}, {1, 11, 21}};
    for (uint32_t i = 0; i < 3; i++) {
        assert(leaf_insert(&leaf, entries[i]) == LEAF_INSERT_OK);
    }
    for (uint32_t i = 3; i < MAX_ENTRIES; i++) {
        struct index_entry entry = {i, i + 10, i + 20};
        assert(leaf_insert(&leaf, entry) == LEAF_INSERT_OK);
    }
    assert(leaf.header.key_count == MAX_ENTRIES);
    assert(leaf.next_leaf == 7);
    for (uint32_t i = 0; i < MAX_ENTRIES; i++) {
        assert(leaf.entries[i].user_id == i);
        assert(leaf.entries[i].page_id == i + 10);
        assert(leaf.entries[i].slot_index == i + 20);
    }

    struct leaf_node before = leaf;
    struct index_entry duplicate = {1, 99, 99};
    assert(leaf_insert(&leaf, duplicate) == LEAF_INSERT_DUPLICATE);
    assert(memcmp(&before, &leaf, sizeof(leaf)) == 0);
    struct index_entry extra = {UINT32_MAX, 1, 0};
    assert(leaf_insert(&leaf, extra) == LEAF_INSERT_FULL);
    assert(memcmp(&before, &leaf, sizeof(leaf)) == 0);

    leaf.header.key_count++;
    assert(leaf_insert(&leaf, extra) == LEAF_INSERT_ERROR);
}

static void test_leaf_split(void) {
    struct leaf_node full = {.header = {NODE_LEAF, MAX_ENTRIES}, .next_leaf = 7};
    for (uint32_t i = 0; i < MAX_ENTRIES; i++) {
        full.entries[i] = (struct index_entry){2 * i + 1, i + 10, i};
    }

    struct leaf_node left = full, right = {0};
    uint32_t separator = 42;
    assert(leaf_split_insert(&left, &right, 8, full.entries[0], &separator)
           == LEAF_INSERT_DUPLICATE);
    assert(leaf_split_insert(&left, &right, 0, full.entries[0], &separator)
           == LEAF_INSERT_ERROR);
    assert(memcmp(&left, &full, sizeof(left)) == 0);
    assert(right.header.key_count == 0 && separator == 42);

    // Exercise every insertion position, including either side of the split.
    for (uint32_t pos = 0; pos <= MAX_ENTRIES; pos++) {
        left = full;
        struct index_entry entry = {2 * pos, 99, 12};
        assert(leaf_split_insert(&left, &right, 8, entry, &separator) == LEAF_INSERT_OK);
        uint32_t mid = (MAX_ENTRIES + 1) / 2;
        assert(left.header.key_count == mid);
        assert(right.header.key_count == MAX_ENTRIES + 1 - mid);
        assert(right.header.node_type == NODE_LEAF);
        assert(left.next_leaf == 8 && right.next_leaf == 7);
        assert(separator == right.entries[0].user_id);
        for (uint32_t i = 0; i <= MAX_ENTRIES; i++) {
            struct index_entry actual = i < mid ? left.entries[i] : right.entries[i - mid];
            struct index_entry expected = i == pos ? entry : full.entries[i < pos ? i : i - 1];
            assert(actual.user_id == expected.user_id);
            assert(actual.page_id == expected.page_id);
            assert(actual.slot_index == expected.slot_index);
        }
    }
}

static void test_internal_child_index(void) {
    struct internal_node node = {.header.node_type = NODE_INTERNAL};
    assert(internal_child_index(&node, 42) == 0);

    for (uint32_t i = 0; i < MAX_KEYS; i++) {
        node.keys[i] = 2 * i + 1;
    }
    node.header.key_count = MAX_KEYS;
    for (uint32_t i = 0; i < MAX_KEYS; i++) {
        assert(internal_child_index(&node, 2 * i) == i);
        assert(internal_child_index(&node, 2 * i + 1) == i + 1);
    }
    assert(internal_child_index(&node, UINT32_MAX) == MAX_KEYS);

    node.header.key_count = 1;
    assert(internal_child_index(&node, 5) == 1);
}

static void test_internal_insert(void) {
    struct internal_node node = {.header.node_type = NODE_INTERNAL};
    assert(internal_insert(&node, 20, 3) == INTERNAL_INSERT_ERROR);
    node.children[0] = 1;
    assert(internal_insert(&node, 20, INVALID_PAGE_ID) == INTERNAL_INSERT_ERROR);
    assert(internal_insert(&node, 20, 1) == INTERNAL_INSERT_ERROR);

    assert(internal_insert(&node, 20, 3) == INTERNAL_INSERT_OK);
    assert(internal_insert(&node, 10, 2) == INTERNAL_INSERT_OK);
    assert(internal_insert(&node, 40, 5) == INTERNAL_INSERT_OK);
    assert(internal_insert(&node, 30, 4) == INTERNAL_INSERT_OK);
    for (uint32_t i = 5; i <= MAX_KEYS; i++) {
        assert(internal_insert(&node, 10 * i, i + 1) == INTERNAL_INSERT_OK);
    }
    assert(node.header.key_count == MAX_KEYS);
    assert(node.children[0] == 1);
    for (uint32_t i = 1; i <= MAX_KEYS; i++) {
        assert(node.keys[i - 1] == 10 * i);
        assert(node.children[i] == i + 1);
    }

    struct internal_node before = node;
    assert(internal_insert(&node, 20, 999) == INTERNAL_INSERT_DUPLICATE);
    assert(internal_insert(&node, 15, 999) == INTERNAL_INSERT_FULL);
    assert(memcmp(&before, &node, sizeof(node)) == 0);
}

static void test_internal_split(void) {
    struct internal_node full = {.header = {NODE_INTERNAL, MAX_KEYS}};
    full.children[0] = 1;
    for (uint32_t i = 0; i < MAX_KEYS; i++) {
        full.keys[i] = 2 * i + 1;
        full.children[i + 1] = i + 2;
    }

    struct internal_node left = full, right = {0};
    uint32_t promoted = 42;
    uint32_t child = MAX_KEYS + 2;
    assert(internal_split_insert(&left, &right, 1, child, &promoted) == INTERNAL_INSERT_DUPLICATE);
    assert(internal_split_insert(&left, &right, 2, 0, &promoted) == INTERNAL_INSERT_ERROR);
    assert(memcmp(&left, &full, sizeof(left)) == 0);
    assert(right.header.key_count == 0 && promoted == 42);

    for (uint32_t pos = 0; pos <= MAX_KEYS; pos++) {
        left = full;
        assert(internal_split_insert(&left, &right, 2 * pos, child, &promoted)
               == INTERNAL_INSERT_OK);
        uint32_t mid = (MAX_KEYS + 1) / 2;
        assert(left.header.key_count == mid);
        assert(right.header.node_type == NODE_INTERNAL);
        assert(right.header.key_count == MAX_KEYS - mid);

        // Reconstruct the ordered keys and children across the parent boundary.
        for (uint32_t i = 0; i <= MAX_KEYS; i++) {
            uint32_t key = i < mid ? left.keys[i] :
                           i == mid ? promoted : right.keys[i - mid - 1];
            assert(key == (i == pos ? 2 * pos : full.keys[i < pos ? i : i - 1]));
        }
        for (uint32_t i = 0; i <= MAX_KEYS + 1; i++) {
            uint32_t id = i <= mid ? left.children[i] : right.children[i - mid - 1];
            assert(id == (i == pos + 1 ? child : full.children[i <= pos ? i : i - 1]));
        }
    }
}

int main(void) {
    test_internal_split();
    test_internal_insert();
    test_internal_child_index();
    test_leaf_split();
    test_leaf_insert();
    struct leaf_node leaf = {.header.node_type = NODE_LEAF};
    assert(leaf_lower_bound(&leaf, 42) == 0);

    // Odd IDs leave a gap before every entry.
    for (uint32_t i = 0; i < MAX_ENTRIES; i++) {
        leaf.entries[i].user_id = 2 * i + 1;
    }
    leaf.header.key_count = MAX_ENTRIES;
    for (uint32_t i = 0; i < MAX_ENTRIES; i++) {
        assert(leaf_lower_bound(&leaf, 2 * i) == i);
        assert(leaf_lower_bound(&leaf, 2 * i + 1) == i);
    }
    assert(leaf_lower_bound(&leaf, UINT32_MAX) == MAX_ENTRIES);

    // Ignore entries outside the occupied prefix.
    leaf.header.key_count = 1;
    assert(leaf_lower_bound(&leaf, 5) == 1);

    puts("B+ tree tests passed!");
    return 0;
}
