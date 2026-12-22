#include "../storage_format.h"
#include "../database.h"
#include "../index.h"
#include "../pager.h"
#include "../page.h"

#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

struct pager setup_db(void) {
    unlink("test.db");
    unlink("test.db.idx");

    assert(initialize_database("test.db") == 0);

    struct pager pager;

    assert(open_database(&pager, "test.db") == 0);

    assert(pager.page_count == 1);
    return pager;
}


void close_db(struct pager *pager) {
    assert(close_database(pager) == 0);
    unlink("test.db");
    unlink("test.db.idx");
}


void test_user_insertion(struct pager *pager) {
    int capacity =
        (PAGE_SIZE - sizeof(struct page_header))
        / sizeof(struct slot);

    // Fill the first page completely.
    for (int i = 0; i < capacity; i++) {
        assert(create_user(pager, "Alice", 21) == 0);
    }

    assert(pager->page_count == 2);

    // Inserting another user must allocate a second page.
    assert(create_user(pager, "Bob", 25) == 0);
    assert(pager->page_count == 3);

    // Reopening must recover the header page and both data pages.
    assert(close_database(pager) == 0);
    assert(open_database(pager, "test.db") == 0);
    assert(pager->page_count == 3);

    unsigned char page[PAGE_SIZE];
    struct slot record;

    // Verify the last user in the first page.
    assert(read_page(pager, 1, page) == 0);
    assert(page_get_slot(page, capacity - 1, &record) == 0);
    assert(record.user.id == capacity);
    assert(strcmp(record.user.name, "Alice") == 0);
    assert(record.user.age == 21);
    assert(record.active == 1);

    // Verify the first user in the second page.
    assert(read_page(pager, 2, page) == 0);
    assert(page_get_slot(page, 0, &record) == 0);
    assert(record.user.id == capacity + 1);
    assert(strcmp(record.user.name, "Bob") == 0);
    assert(record.user.age == 25);
    assert(record.active == 1);

    printf("User insertion test passed!\n");
}


void test_find_user(struct pager *pager) {
    struct search_result result;

    // Searching an empty database should fail.
    assert(find_user(pager, 1, &result) != 0);

    int capacity =
        (PAGE_SIZE - sizeof(struct page_header))
        / sizeof(struct slot);

    // Fill the first page.
    for (int i = 0; i < capacity; i++) {
        assert(create_user(pager, "Alice", 21) == 0);
    }

    // Force allocation of a second page.
    assert(create_user(pager, "Bob", 25) == 0);

    // Verify a record in the first page.
    assert(find_user(pager, 1, &result) == 0);
    assert(result.page_id == 1);
    assert(result.slot_index == 0);
    assert(result.slot.user.id == 1);
    assert(strcmp(result.slot.user.name, "Alice") == 0);
    assert(result.slot.user.age == 21);

    // Verify a record in the second page.
    assert(find_user(pager, capacity + 1, &result) == 0);
    assert(result.page_id == 2);
    assert(result.slot_index == 0);
    assert(result.slot.user.id == capacity + 1);
    assert(strcmp(result.slot.user.name, "Bob") == 0);
    assert(result.slot.user.age == 25);
    assert(result.slot.active == 1);

    // Searching for a nonexistent user should fail.
    assert(find_user(pager, capacity + 2, &result) != 0);

    printf("Find user test passed!\n");
}


void test_find_inactive_user(struct pager *pager) {
    assert(create_user(pager, "Alice", 21) == 0);

    unsigned char page[PAGE_SIZE];
    struct slot slot;

    assert(read_page(pager, 1, page) == 0);
    assert(page_get_slot(page, 0, &slot) == 0);

    // Simulate logical deletion.
    slot.active = 0;
    memcpy(page + sizeof(struct page_header),
           &slot, sizeof(slot));

    assert(write_page(pager, 1, page) == 0);

    // Inactive records should not be returned.
    struct search_result result;
    assert(find_user(pager, 1, &result) != 0);

    printf("Find inactive user test passed!\n");
}

void test_update_user_age(struct pager *pager) {
    // Create three neighboring records.
    assert(create_user(pager, "Alice", 21) == 0);
    assert(create_user(pager, "Bob", 25) == 0);
    assert(create_user(pager, "Charlie", 30) == 0);

    // Update a record with a nonzero slot index.
    assert(update_user_age(pager, 2, 40) == 0);

    struct search_result result;

    // Verify the updated user.
    assert(find_user(pager, 2, &result) == 0);
    assert(result.slot.user.age == 40);
    assert(result.slot.user.id == 2);
    assert(strcmp(result.slot.user.name, "Bob") == 0);
    assert(result.slot.active == 1);
    assert(result.slot_index == 1);

    // Verify neighboring records remain unchanged.
    assert(find_user(pager, 1, &result) == 0);
    assert(result.slot.user.age == 21);
    assert(strcmp(result.slot.user.name, "Alice") == 0);

    assert(find_user(pager, 3, &result) == 0);
    assert(result.slot.user.age == 30);
    assert(strcmp(result.slot.user.name, "Charlie") == 0);

    // Updating must not allocate another page.
    assert(pager->page_count == 2);

    printf("Update user age test passed!\n");
}


void test_invalid_user_updates(struct pager *pager) {
    assert(create_user(pager, "Alice", 21) == 0);

    // Reject invalid ages.
    assert(update_user_age(pager, 1, 0) != 0);
    assert(update_user_age(pager, 1, -5) != 0);

    // Reject nonexistent users.
    assert(update_user_age(pager, 999, 30) != 0);

    struct search_result result;

    // Failed updates must leave the existing record unchanged.
    assert(find_user(pager, 1, &result) == 0);
    assert(result.slot.user.age == 21);
    assert(strcmp(result.slot.user.name, "Alice") == 0);
    assert(pager->page_count == 2);

    printf("Invalid user updates test passed!\n");
}


void test_delete_user(struct pager *pager) {
    // Create three neighboring records.
    assert(create_user(pager, "Alice", 21) == 0);
    assert(create_user(pager, "Bob", 25) == 0);
    assert(create_user(pager, "Charlie", 30) == 0);

    // Delete the middle record.
    assert(delete_user(pager, 2) == 0);

    struct search_result result;

    // Deleted users must not be accessible or modifiable.
    assert(find_user(pager, 2, &result) != 0);
    assert(delete_user(pager, 2) != 0);
    assert(update_user_age(pager, 40, 2) != 0);

    // Reject deletion of nonexistent users.
    assert(delete_user(pager, 999) != 0);

    // Verify neighboring records remain intact.
    assert(find_user(pager, 1, &result) == 0);
    assert(result.slot.user.age == 21);
    assert(strcmp(result.slot.user.name, "Alice") == 0);

    assert(find_user(pager, 3, &result) == 0);
    assert(result.slot.user.age == 30);
    assert(strcmp(result.slot.user.name, "Charlie") == 0);

    // Verify that the deleted slot still exists physically.
    unsigned char buffer[PAGE_SIZE];
    struct slot slot;

    assert(read_page(pager, 1, buffer) == 0);
    assert(page_get_slot(buffer, 1, &slot) == 0);

    assert(slot.active == 0);
    assert(slot.user.id == 2);
    assert(slot.user.age == 25);
    assert(strcmp(slot.user.name, "Bob") == 0);

    // Logical deletion must preserve allocated slot count.
    uint32_t slot_count;
    memcpy(&slot_count, buffer, sizeof(slot_count));

    assert(slot_count == 3);
    assert(pager->page_count == 2);

    printf("Delete user test passed!\n");
}

static void test_index_recovery(void) {
    struct pager pager = setup_db();
    struct search_result result;
    int count = MAX_ENTRIES + 10;
    for (int id = 1; id <= count; id++) {
        assert(create_user(&pager, "Alice", 21) == 0);
    }
    assert(update_user_age(&pager, count, 42) == 0);
    assert(delete_user(&pager, 2) == 0);
    assert(close_database(&pager) == 0);

    struct index idx;
    struct index_entry entry;
    assert(open_index(&idx, "test.db.idx") == 0);
    assert(idx.root_page_id != 1);
    assert(index_find(&idx, count, &entry) == INDEX_OK);
    assert(close_index(&idx) == 0);

    assert(open_database(&pager, "test.db") == 0);
    assert(find_user(&pager, count, &result) == 0);
    assert(result.page_id == entry.page_id && result.slot_index == entry.slot_index);
    assert(result.slot.user.age == 42);
    assert(find_user(&pager, 2, &result) != 0);
    assert(close_database(&pager) == 0);

    // Save the old tree and open the database without an index.
    assert(rename("test.db.idx", "test.db.idx.old") == 0);
    assert(open_database(&pager, "test.db") == 0);
    assert(find_user(&pager, count, &result) == 0);
    assert(find_user(&pager, 2, &result) != 0);
    assert(create_user(&pager, "Bob", 25) == 0);
    assert(close_database(&pager) == 0);

    // Restoring an older tree must not hide the last insertion.
    assert(rename("test.db.idx.old", "test.db.idx") == 0);
    assert(open_database(&pager, "test.db") == 0);
    assert(find_user(&pager, count + 1, &result) == 0);
    assert(strcmp(result.slot.user.name, "Bob") == 0);
    assert(find_user(&pager, 2, &result) != 0);
    close_db(&pager);
    puts("Indexed CRUD and recovery tests passed!");
}

int main(void) {
    test_index_recovery();
    struct pager pager = setup_db();
    test_user_insertion(&pager);
    close_db(&pager);

    pager = setup_db();
    test_find_user(&pager);
    close_db(&pager);

    pager = setup_db();
    test_find_inactive_user(&pager);
    close_db(&pager);

    pager = setup_db();
    test_update_user_age(&pager);
    close_db(&pager);

    pager = setup_db();
    test_invalid_user_updates(&pager);
    close_db(&pager);

    pager = setup_db();
    test_delete_user(&pager);
    close_db(&pager);

    return 0;
}