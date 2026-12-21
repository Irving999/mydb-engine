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

    if (index_header.root_page_id == INVALID_PAGE_ID ||
        index_header.root_page_id >= pager.page_count) {
        fprintf(stderr, "root node id in invalid\n");
        close(fd);
        return 1;
    }

    // Ensure page exists
    if (read_page(&pager, index_header.root_page_id, buffer) != 0) {
        fprintf(stderr, "error reading root page\n");
        close(fd);
        return 1;
    }

    struct node_header node_header;
    memcpy(&node_header, buffer, sizeof(node_header));

    // Node type validation
    if (node_header.node_type != NODE_INTERNAL && node_header.node_type != NODE_LEAF) {
        fprintf(stderr, "page is not a valid node\n");
        close(fd);
        return 1;
    }

    if (node_header.node_type == NODE_INTERNAL && node_header.key_count > MAX_KEYS) {
        fprintf(stderr, "internal node exceeds max size\n");
        close(fd);
        return 1;
    }

    if (node_header.node_type == NODE_LEAF && node_header.key_count > MAX_ENTRIES) {
        fprintf(stderr, "internal node exceeds max size\n");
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