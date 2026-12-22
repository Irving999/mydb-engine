#include "../index.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void append_leaf(struct pager *pager, uint32_t key) {
    struct leaf_node leaf = {
        .header = {NODE_LEAF, 1},
        .entries = {{key, key + 1, 3}}
    };
    unsigned char page[PAGE_SIZE] = {0};
    memcpy(page, &leaf, sizeof(leaf));
    assert(allocate_page(pager, page) == 0);
}

static void test_nonroot_splits(const char *path) {
    struct index idx;
    assert(initialize_index(path) == 0);
    assert(open_index(&idx, path) == 0);

    // Grow the right edge, then fill gaps from the left to split earlier leaves.
    for (uint32_t offset = 0; offset < 3; offset++) {
        for (uint32_t key = offset; key < 6 * MAX_ENTRIES; key += 3) {
            struct index_entry entry = {key, key + 1, 3};
            assert(index_insert(&idx, entry) == INDEX_OK);
        }
    }
    assert(close_index(&idx) == 0);
    assert(open_index(&idx, path) == 0);
    assert(idx.root_page_id == 3);
    unsigned char page[PAGE_SIZE];
    struct internal_node root;
    assert(read_page(&idx.pager, idx.root_page_id, page) == 0);
    memcpy(&root, page, sizeof(root));
    assert(root.header.key_count > 2 && root.header.key_count <= MAX_KEYS);
    assert(root.children[1] != 2);  // A new sibling was inserted before page 2.
    assert(idx.pager.page_count == root.header.key_count + 3);

    uint32_t key = 0;
    for (uint32_t i = 0; i <= root.header.key_count; i++) {
        struct leaf_node leaf;
        assert(read_page(&idx.pager, root.children[i], page) == 0);
        memcpy(&leaf, page, sizeof(leaf));
        assert(leaf.header.node_type == NODE_LEAF && leaf.header.key_count <= MAX_ENTRIES);
        if (i) assert(root.keys[i - 1] == leaf.entries[0].user_id);
        assert(leaf.next_leaf == (i < root.header.key_count ? root.children[i + 1] : INVALID_PAGE_ID));
        for (uint32_t j = 0; j < leaf.header.key_count; j++, key++) {
            struct index_entry result;
            assert(leaf.entries[j].user_id == key);
            assert(index_find(&idx, key, &result) == INDEX_OK);
            assert(result.page_id == key + 1 && result.slot_index == 3);
        }
    }
    assert(key == 6 * MAX_ENTRIES);
    assert(close_index(&idx) == 0);
    assert(unlink(path) == 0);
}

static void test_tree_growth(const char *path) {
    struct index idx;
    assert(initialize_index(path) == 0);
    assert(open_index(&idx, path) == 0);

    // Ascending inserts first split the internal root, then its right child.
    uint32_t leaf_size = (MAX_ENTRIES + 1) / 2;
    uint32_t root_split = MAX_ENTRIES + 1 + MAX_KEYS * leaf_size;
    uint32_t total = root_split + ((MAX_KEYS + 1) / 2 + 1) * leaf_size;
    uint32_t root_id = 0;
    for (uint32_t key = 1; key <= total; key++) {
        struct index_entry entry = {key, key + 1, 3};
        assert(index_insert(&idx, entry) == INDEX_OK);
        if (key == root_split) {
            root_id = idx.root_page_id;
            assert(root_id != 3);
            assert(close_index(&idx) == 0);
            assert(open_index(&idx, path) == 0);
            assert(idx.root_page_id == root_id);
        }
    }
    assert(close_index(&idx) == 0);
    assert(open_index(&idx, path) == 0);
    assert(idx.root_page_id == root_id);
    unsigned char page[PAGE_SIZE];
    struct internal_node root;
    assert(read_page(&idx.pager, root_id, page) == 0);
    memcpy(&root, page, sizeof(root));
    assert(root.header.node_type == NODE_INTERNAL && root.header.key_count == 2);
    assert(root.children[0] == 3);
    for (uint32_t key = 1; key <= total; key++) {
        struct index_entry result;
        assert(index_find(&idx, key, &result) == INDEX_OK);
        assert(result.user_id == key && result.page_id == key + 1 && result.slot_index == 3);
    }
    assert(close_index(&idx) == 0);
    assert(unlink(path) == 0);
}

int main(void) {
    char path[64];
    snprintf(path, sizeof(path), "test-index-%ld.db", (long)getpid());
    assert(initialize_index(path) == 0);
    struct index idx;
    assert(open_index(&idx, path) == 0);
    struct index_entry result;
    assert(index_find(&idx, 10, &result) == INDEX_NOT_FOUND);

    for (uint32_t key = MAX_ENTRIES; key > 0; key--) {
        struct index_entry entry = {key, key + 1, 3};
        assert(index_insert(&idx, entry) == INDEX_OK);
    }
    struct index_entry duplicate = {1, 99, 2};
    struct index_entry extra = {MAX_ENTRIES + 1, 2, 1};
    assert(index_insert(&idx, duplicate) == INDEX_DUPLICATE);
    assert(idx.pager.page_count == 2);
    assert(index_insert(&idx, extra) == INDEX_OK);
    assert(idx.root_page_id == 3);
    assert(index_find(&idx, extra.user_id, &result) == INDEX_OK);
    assert(close_index(&idx) == 0);
    assert(open_index(&idx, path) == 0);
    assert(idx.pager.page_count == 4);
    assert(idx.root_page_id == 3);
    assert(index_find(&idx, extra.user_id, &result) == INDEX_OK);
    assert(result.page_id == 2 && result.slot_index == 1);
    unsigned char page[PAGE_SIZE];
    struct internal_node root;
    assert(read_page(&idx.pager, idx.root_page_id, page) == 0);
    memcpy(&root, page, sizeof(root));
    assert(root.header.node_type == NODE_INTERNAL && root.header.key_count == 1);
    assert(root.keys[0] == (MAX_ENTRIES + 1) / 2 + 1);
    assert(root.children[0] == 1 && root.children[1] == 2);
    struct leaf_node leaf;
    assert(read_page(&idx.pager, 1, page) == 0);
    memcpy(&leaf, page, sizeof(leaf));
    assert(leaf.next_leaf == 2);
    assert(read_page(&idx.pager, 2, page) == 0);
    memcpy(&leaf, page, sizeof(leaf));
    assert(leaf.next_leaf == INVALID_PAGE_ID && leaf.entries[0].user_id == root.keys[0]);
    for (uint32_t key = 1; key <= MAX_ENTRIES; key++) {
        assert(index_find(&idx, key, &result) == INDEX_OK);
        assert(result.user_id == key && result.page_id == key + 1 && result.slot_index == 3);
    }

    assert(close_index(&idx) == 0);
    assert(unlink(path) == 0);
    assert(initialize_index(path) == 0);
    assert(open_index(&idx, path) == 0);

    // Page 1 routes to leaves 2, 3 and 4. Equality goes right.
    append_leaf(&idx.pager, 10);
    append_leaf(&idx.pager, 20);
    append_leaf(&idx.pager, 30);
    root = (struct internal_node){
        .header = {NODE_INTERNAL, 2},
        .keys = {20, 30},
        .children = {2, 3, 4}
    };
    memset(page, 0, sizeof(page));
    memcpy(page, &root, sizeof(root));
    assert(write_page(&idx.pager, idx.root_page_id, page) == 0);
    struct index_entry middle = {25, 9, 4};
    assert(index_insert(&idx, middle) == INDEX_OK);
    assert(close_index(&idx) == 0);
    assert(open_index(&idx, path) == 0);
    assert(index_find(&idx, 25, &result) == INDEX_OK);
    assert(result.page_id == 9 && result.slot_index == 4);
    assert(unlink(path) == 0);

    for (uint32_t key = 10; key <= 30; key += 10) {
        assert(index_find(&idx, key, &result) == INDEX_OK);
        assert(result.user_id == key && result.page_id == key + 1 && result.slot_index == 3);
    }
    assert(index_find(&idx, 0, &result) == INDEX_NOT_FOUND);
    assert(index_find(&idx, 19, &result) == INDEX_NOT_FOUND);
    assert(index_find(&idx, UINT32_MAX, &result) == INDEX_NOT_FOUND);
    assert(result.user_id == 30);

    struct node_header bad = {NODE_LEAF, MAX_ENTRIES + 1};
    memcpy(page, &bad, sizeof(bad));
    assert(write_page(&idx.pager, 2, page) == 0);
    assert(index_find(&idx, 10, &result) == INDEX_ERROR);

    // Point the middle child back to the root.
    root.children[1] = idx.root_page_id;
    memcpy(page, &root, sizeof(root));
    assert(write_page(&idx.pager, idx.root_page_id, page) == 0);
    assert(index_find(&idx, 20, &result) == INDEX_ERROR);
    assert(close_index(&idx) == 0);
    test_nonroot_splits(path);
    test_tree_growth(path);
    puts("Index lookup and insertion tests passed!");
    return 0;
}
