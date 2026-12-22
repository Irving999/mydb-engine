#include "btree.h"
#include "index.h"
#include "pager.h"
#include "storage_format.h"

#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>

int initialize_index(const char *filename) {
    // Create the index file
    int fd = open(filename, O_CREAT | O_WRONLY | O_EXCL, 0644);

    if (fd == -1) {
        if (errno == EEXIST) {
            return 2;
        }

        perror("open");
        return 1;
    }

    // Create the index header
    struct index_header header = {
        .magic = INDEX_MAGIC,
        .version = INDEX_VERSION,
        .root_page_id = 1
    };

    struct pager pager = {
        .fd = fd,
        .page_count = 0
    };

    unsigned char buffer[PAGE_SIZE] = {0};

    memcpy(buffer, &header, sizeof(header));

    if (allocate_page(&pager, buffer) != 0) {
        fprintf(stderr, "error allocating page\n");
        close(fd);
        unlink(filename);
        return 1;
    }

    // Create the leaf node
    struct node_header node_header = {
        .node_type = NODE_LEAF,
        .key_count = 0
    };

    struct leaf_node leaf_node = {
        .header = node_header,
        .next_leaf = INVALID_PAGE_ID
    };

    memset(buffer, 0, PAGE_SIZE);
    memcpy(buffer, &leaf_node, sizeof(leaf_node));

    if (allocate_page(&pager, buffer) != 0) {
        fprintf(stderr, "error writing leaf node\n");
        close(fd);
        unlink(filename);
        return 1;
    }

    if (close(fd) == -1) {
        perror("close");
        return 1;
    }
    
    return 0;
}

union node_page {
    unsigned char bytes[PAGE_SIZE];
    struct node_header header;
    struct internal_node internal;
    struct leaf_node leaf;
};

static int read_node(struct pager *pager, uint32_t page_id, union node_page *node) {
    if (page_id == INVALID_PAGE_ID || read_page(pager, page_id, node->bytes)) {
        return 1;
    }

    switch (node->header.node_type) {
        case NODE_LEAF:
            return node->header.key_count > MAX_ENTRIES;
        case NODE_INTERNAL:
            return node->header.key_count == 0 || node->header.key_count > MAX_KEYS;
        default:
            return 1;
    }
}

#define MAX_TREE_HEIGHT 32

struct ancestor_path {
    uint32_t pages[MAX_TREE_HEIGHT];
    unsigned count;
};

static int find_leaf(struct index *index, uint32_t user_id,
                     uint32_t *page_id, struct ancestor_path *path, union node_page *node) {
    if (path) path->count = 0;
    *page_id = index->root_page_id;

    // Even binary branching exhausts 32-bit page IDs in 32 levels.
    // Bound the walk so corrupt child pointers cannot cause an infinite loop.
    for (unsigned depth = 0; depth < MAX_TREE_HEIGHT; depth++) {
        if (read_node(&index->pager, *page_id, node)) {
            return 1;
        }
        if (node->header.node_type == NODE_LEAF) {
            return 0;
        }
        uint32_t child = internal_child_index(&node->internal, user_id);
        if (path) path->pages[path->count++] = *page_id;
        *page_id = node->internal.children[child];
    }
    return 1;
}

enum index_status index_find(struct index *index, uint32_t user_id,
                             struct index_entry *result) {
    uint32_t page_id;
    union node_page node;
    if (find_leaf(index, user_id, &page_id, NULL, &node)) {
        return INDEX_ERROR;
    }

    uint32_t pos = leaf_lower_bound(&node.leaf, user_id);
    if (pos == node.header.key_count || node.leaf.entries[pos].user_id != user_id) {
        return INDEX_NOT_FOUND;
    }

    *result = node.leaf.entries[pos];
    return INDEX_OK;
}

static int grow_root(struct index *index, uint32_t left_id, uint32_t separator,
                     uint32_t right_id) {
    union node_page root = {0};
    root.internal.header.node_type = NODE_INTERNAL;
    root.internal.children[0] = left_id;
    if (internal_insert(&root.internal, separator, right_id) != INTERNAL_INSERT_OK) {
        return 1;
    }

    uint32_t root_id = index->pager.page_count;
    if (root_id == UINT32_MAX || allocate_page(&index->pager, root.bytes)) return 1;

    struct index_header header = {INDEX_MAGIC, INDEX_VERSION, root_id};
    unsigned char buffer[PAGE_SIZE];
    if (read_page(&index->pager, 0, buffer)) return 1;
    memcpy(buffer, &header, sizeof(header));
    if (write_page(&index->pager, 0, buffer)) return 1;
    index->root_page_id = root_id;
    return 0;
}

// Publish a split in its parent. Each recursive call consumes one ancestor.
static int propagate_split(struct index *index, struct ancestor_path *path,
                           uint32_t left_id, uint32_t separator, uint32_t right_id) {
    if (!path->count) {
        return grow_root(index, left_id, separator, right_id);
    }

    struct pager *pager = &index->pager;
    uint32_t parent_id = path->pages[--path->count];
    union node_page parent;
    if (read_node(pager, parent_id, &parent) || parent.header.node_type != NODE_INTERNAL) {
        return 1;
    }
    uint32_t pos = internal_child_index(&parent.internal, separator);
    if (parent.internal.children[pos] != left_id) return 1;

    union node_page original = parent;
    enum internal_insert_status status = internal_insert(&parent.internal, separator, right_id);
    if (status == INTERNAL_INSERT_OK) {
        if (!write_page(pager, parent_id, parent.bytes)) return 0;
        write_page(pager, parent_id, original.bytes);
        return 1;
    }
    if (status != INTERNAL_INSERT_FULL || pager->page_count == UINT32_MAX) return 1;

    union node_page sibling = {0};
    uint32_t promoted;
    if (internal_split_insert(&parent.internal, &sibling.internal, separator,
                              right_id, &promoted) != INTERNAL_INSERT_OK) {
        return 1;
    }

    uint32_t sibling_id = pager->page_count;
    if (allocate_page(pager, sibling.bytes)) return 1;
    if (write_page(pager, parent_id, parent.bytes) ||
        propagate_split(index, path, parent_id, promoted, sibling_id)) {
        // Best effort rollback as the recursion unwinds.
        write_page(pager, parent_id, original.bytes);
        return 1;
    }
    return 0;
}

static enum index_status split_leaf(struct index *index, uint32_t left_id,
                                    struct ancestor_path *path, const union node_page *original,
                                    struct index_entry entry) {
    struct pager *pager = &index->pager;
    uint32_t right_id = pager->page_count;
    if (right_id == UINT32_MAX) return INDEX_ERROR;

    union node_page left = *original, right = {0};
    uint32_t separator;
    if (leaf_split_insert(&left.leaf, &right.leaf, right_id, entry, &separator)
        != LEAF_INSERT_OK) {
        return INDEX_ERROR;
    }

    if (allocate_page(pager, right.bytes)) return INDEX_ERROR;
    if (write_page(pager, left_id, left.bytes) ||
        propagate_split(index, path, left_id, separator, right_id)) {
        write_page(pager, left_id, original->bytes);
        return INDEX_ERROR;
    }
    return INDEX_OK;
}

enum index_status index_insert(struct index *index, struct index_entry entry) {
    uint32_t page_id;
    struct ancestor_path path;
    union node_page node;
    if (find_leaf(index, entry.user_id, &page_id, &path, &node)) {
        return INDEX_ERROR;
    }

    switch (leaf_insert(&node.leaf, entry)) {
        case LEAF_INSERT_OK:
            return write_page(&index->pager, page_id, node.bytes) ? INDEX_ERROR : INDEX_OK;
        case LEAF_INSERT_DUPLICATE:
            return INDEX_DUPLICATE;
        case LEAF_INSERT_FULL:
            return split_leaf(index, page_id, &path, &node, entry);
        default:
            return INDEX_ERROR;
    }
}

int open_index(struct index *index, const char *filename) {
    int fd = open(filename, O_RDWR);

    if (fd == -1) {
        perror("open");
        return 1;
    }

    // Validate file size
    struct stat file_info;

    if (fstat(fd, &file_info) == -1) {
        perror("fstat");
        close(fd);
        return 1;
    }

    // Index file must have at least 2 pages: header and root
    if (file_info.st_size < 2 * PAGE_SIZE || file_info.st_size % PAGE_SIZE != 0) {
        fprintf(stderr, "page is corrupted\n");
        close(fd);
        return 1;
    }

    uintmax_t page_count = file_info.st_size / PAGE_SIZE;

    if (page_count > UINT32_MAX) {
        fprintf(stderr, "index file exceeds page limit\n");
        close(fd);
        return 1;
    }

    struct pager pager = {
        .fd = fd,
        .page_count = (uint32_t)page_count
    };

    // Validate file header
    unsigned char buffer[PAGE_SIZE];

    if (read_page(&pager, 0, buffer) != 0) {
        fprintf(stderr, "error reading index header page\n");
        close(fd);
        return 1;
    }

    struct index_header index_header;
    memcpy(&index_header, buffer, sizeof(index_header));

    if (index_header.magic != INDEX_MAGIC || index_header.version != INDEX_VERSION) {
        fprintf(stderr, "index magic or version is corrupted\n");
        close(fd);
        return 1;
    }

    union node_page root;
    if (read_node(&pager, index_header.root_page_id, &root)) {
        fprintf(stderr, "invalid index root page\n");
        close(fd);
        return 1;
    }

    index->pager = pager;
    index->root_page_id = index_header.root_page_id;

    return 0;
}

int close_index(struct index *index) {
    int fd = index->pager.fd;
    index->pager.fd = -1;

    if (close(fd) == -1) {
        perror("close");
        return 1;
    }

    return 0;
}
