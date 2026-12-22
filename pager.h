#ifndef PAGER_H
#define PAGER_H

#include <stdint.h>

struct pager {
    int fd;
    uint32_t page_count;
    struct database_state *database;
};

int read_page(
    struct pager *pager,
    uint32_t page_id,
    unsigned char *page
);

int write_page(
    struct pager *pager,
    uint32_t page_id,
    const unsigned char *page
);

int allocate_page(
    struct pager *pager,
    const unsigned char *page
);

#endif