#include "pager.h"
#include "storage_format.h"

#include <stdio.h>
#include <unistd.h>
#include <stddef.h>

int read_page(struct pager *pager, uint32_t page_id, unsigned char *page) {
    if (page_id >= pager->page_count) {
        fprintf(stderr, "page does not exist\n");
        return 1;
    }

    off_t offset = PAGE_SIZE * (off_t)page_id;

    if (lseek(pager->fd, offset, SEEK_SET) == -1) {
        perror("lseek");
        return 1;
    }

    if (read(pager->fd, page, PAGE_SIZE) != PAGE_SIZE) {
        fprintf(stderr, "error reading page\n");
        return 1;
    }

    return 0;
}

int write_page(struct pager *pager, uint32_t page_id, const unsigned char *page) {
    if (page_id >= pager->page_count) {
        fprintf(stderr, "page does not exist\n");
        return 1;
    }

    off_t offset = (off_t)page_id * PAGE_SIZE;

    if (lseek(pager->fd, offset, SEEK_SET) == -1) {
        perror("lseek");
        return 1;
    }

    if (write(pager->fd, page, PAGE_SIZE) != PAGE_SIZE) {
        fprintf(stderr, "error writing page\n");
        return 1;
    }

    return 0;
}


int allocate_page(struct pager *pager, const unsigned char *page) {
    off_t offset = (off_t)pager->page_count * PAGE_SIZE;

    if (lseek(pager->fd, offset, SEEK_SET) == -1) {
        perror("lseek");
        return 1;
    }

    if (write(pager->fd, page, PAGE_SIZE) != PAGE_SIZE) {
        fprintf(stderr, "error allocating page\n");
        return 1;
    }

    pager->page_count++;

    return 0;
}