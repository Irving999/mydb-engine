#include "../storage_format.h"
#include "../pager.h"

#include <assert.h>
#include <sys/stat.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h> 

struct pager setup_db(void) {
    int fd = open("test.db", O_CREAT | O_RDWR | O_TRUNC, 0644);

    assert(fd != -1);

    struct pager pager = {
        .fd = fd,
        .page_count = 0
    };

    return pager;
}


void close_db(int fd) {
    close(fd);
    unlink("test.db");
}


static void assert_page_count(const struct pager *pager, uint32_t expected) {
    struct stat st;
    assert(fstat(pager->fd, &st) == 0);
    assert(st.st_size == (off_t)expected * PAGE_SIZE);
    assert(pager->page_count == expected);
}


void test_allocation_once(struct pager *pager) {
    // Allocate one page
    unsigned char page[PAGE_SIZE];
    memset(page, 'A', PAGE_SIZE);

    assert(allocate_page(pager, page) == 0);

    // Verify disk and memory page count increases
    assert_page_count(pager, 1);

    // Ensure contents of page do not change
    unsigned char buffer[PAGE_SIZE];

    assert(read_page(pager, 0, buffer) == 0);
    assert(memcmp(page, buffer, PAGE_SIZE) == 0);

    printf("Single allocation test passed!\n");
}


void test_multiple_allocations(struct pager *pager) {
    // Allocate two pages
    unsigned char page1[PAGE_SIZE];
    unsigned char page2[PAGE_SIZE];

    memset(page1, 'A', PAGE_SIZE);
    memset(page2, 'B', PAGE_SIZE);

    assert(allocate_page(pager, page1) == 0);
    assert(allocate_page(pager, page2) == 0);

    // Verify page count increases accordingly
    assert_page_count(pager, 2);

    // Verify contents remain unchanged
    unsigned char buffer1[PAGE_SIZE];
    unsigned char buffer2[PAGE_SIZE];

    assert(read_page(pager, 0, buffer1) == 0);
    assert(read_page(pager, 1, buffer2) == 0);

    assert(memcmp(page1, buffer1, PAGE_SIZE) == 0);
    assert(memcmp(page2, buffer2, PAGE_SIZE) == 0);

    printf("Multiple allocations test passed!\n");
}


void test_page_overwrite(struct pager *pager) {
    // Create two distinct pages
    unsigned char page[PAGE_SIZE];
    memset(page, 'A', PAGE_SIZE);
    assert(allocate_page(pager, page) == 0);

    memset(page, 'B', PAGE_SIZE);
    assert(allocate_page(pager, page) == 0);

    // Overwrite first page
    memset(page, 'C', PAGE_SIZE);
    assert(write_page(pager, 0, page) == 0);

    unsigned char buffer[PAGE_SIZE];
    assert(read_page(pager, 0, buffer) == 0);
    assert(memcmp(page, buffer, PAGE_SIZE) == 0);

    // Verify neighboring page remains unchanged
    memset(page, 'B', PAGE_SIZE);
    assert(read_page(pager, 1, buffer) == 0);
    assert(memcmp(buffer, page, PAGE_SIZE) == 0);

    // Verify overwriting does not change disk and memory page count
    assert_page_count(pager, 2);

    printf("Page overwrite test passed!\n");
}


void test_invalid_page_is_rejected(struct pager *pager) {
    // Allocate one valid page.
    unsigned char page[PAGE_SIZE];
    memset(page, 'A', PAGE_SIZE);
    assert(allocate_page(pager, page) == 0);

    unsigned char buffer[PAGE_SIZE];

    // Verify that invalid page IDs are rejected.
    assert(read_page(pager, 1, buffer) != 0);
    assert(read_page(pager, 999, buffer) != 0);

    // Use different contents to detect accidental overwrites.
    memset(buffer, 'B', PAGE_SIZE);

    assert(write_page(pager, 1, buffer) != 0);
    assert(write_page(pager, 999, buffer) != 0);

    // Verify that the valid page remains unchanged.
    assert(read_page(pager, 0, buffer) == 0);
    assert(memcmp(page, buffer, PAGE_SIZE) == 0);

    // Verify that rejected operations did not change metadata.
    assert_page_count(pager, 1);

    printf("Invalid page tests passed!\n");
}


void test_persistence(struct pager *pager) {
    unsigned char page[PAGE_SIZE];
    unsigned char buffer[PAGE_SIZE];

    // Allocate two distinguishable pages.
    memset(page, 'A', PAGE_SIZE);
    assert(allocate_page(pager, page) == 0);

    memset(page, 'B', PAGE_SIZE);
    assert(allocate_page(pager, page) == 0);

    // Close without deleting the database.
    assert(close(pager->fd) == 0);

    // Reopen without truncating existing contents.
    int fd = open("test.db", O_RDWR);
    assert(fd != -1);

    pager->fd = fd;
    assert_page_count(pager, 2);

    // Verify the first page survived.
    memset(page, 'A', PAGE_SIZE);
    assert(read_page(pager, 0, buffer) == 0);
    assert(memcmp(page, buffer, PAGE_SIZE) == 0);

    // Verify the second page survived.
    memset(page, 'B', PAGE_SIZE);
    assert(read_page(pager, 1, buffer) == 0);
    assert(memcmp(page, buffer, PAGE_SIZE) == 0);

    printf("Persistence test passed!\n");
}


int main(void) {
    struct pager pager = setup_db();
    test_allocation_once(&pager);
    close_db(pager.fd);

    pager = setup_db();
    test_multiple_allocations(&pager);
    close_db(pager.fd);

    pager = setup_db();
    test_page_overwrite(&pager);
    close_db(pager.fd);

    pager = setup_db();
    test_invalid_page_is_rejected(&pager);
    close_db(pager.fd);

    pager = setup_db();
    test_persistence(&pager);
    close_db(pager.fd);

    return 0;
}