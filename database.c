#include "database.h"
#include "pager.h"
#include "page.h"
#include "storage_format.h"

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <stddef.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int next_id = 1;

int create_user(struct pager *pager, const char *name, int age) {
    // Validate name and age
    if (age <= 0) {
        fprintf(stderr, "age must be greater than 0\n");
        return 1;
    }

    if (strlen(name) > 32) {
        fprintf(stderr, "name is too long\n");
        return 1;
    }

    struct user new_user = {0};
    strcpy(new_user.name, name);
    new_user.age = age;
    new_user.id = next_id;

    // Persist next_id before updating memory
    uint32_t new_next_id = (uint32_t)next_id + 1;

    if (lseek(pager->fd, offsetof(struct db_header, next_id), SEEK_SET) == -1) {
        perror("lseek");
        return 1;
    }

    if (write(pager->fd, &new_next_id, sizeof(new_next_id)) != sizeof(new_next_id)) {
        fprintf(stderr, "error updating next id\n");
        return 1;
    }

    next_id = new_next_id;

    struct slot slot = {
        .user = new_user,
        .active = 1
    };

    unsigned char new_page[PAGE_SIZE] = {0};

    enum page_insert_status status;

    // Create the first data page when only the header exists
    if (pager->page_count == 1) {
        status = page_insert_slot(new_page, &slot);

        if (status == PAGE_INSERT_ERROR) {
            fprintf(stderr, "could not create new page\n");
            return 1;
        }

        if (allocate_page(pager, new_page) != 0) {
            fprintf(stderr, "could not create new page\n");
            return 1;
        }
    } else {
        // Check last page availability
        if (read_page(pager, pager->page_count - 1, new_page) != 0) {
            fprintf(stderr, "error reading last page\n");
            return 1;
        }

        status = page_insert_slot(new_page, &slot);

        // Last page is full, create new page
        if (status == PAGE_INSERT_FULL) {
            memset(new_page, 0, PAGE_SIZE);

            if (page_insert_slot(new_page, &slot) != 0) {
                fprintf(stderr, "could not create new page\n");
                return 1;
            }

            if (allocate_page(pager, new_page) != 0) {
                fprintf(stderr, "could not create new page\n");
                return 1;
            }
        } else if (status == PAGE_INSERT_OK) {
            // Write page to storage
            if (write_page(pager, pager->page_count - 1, new_page) != 0) {
                fprintf(stderr, "error writing into existing page\n");
                return 1;
            }
        } else {
            fprintf(stderr, "could not insert slot\n");
            return 1;
        }
    }

    return 0;
}


int find_user(struct pager *pager, int user_id, struct search_result *result) {
    unsigned char buffer[PAGE_SIZE];
    struct slot slot;

    // Find page user belongs to
    for (uint32_t page_id = 1; page_id < pager->page_count; page_id++) {
        if (read_page(pager, page_id, buffer) != 0) {
            fprintf(stderr, "error reading page\n");
            return 1;
        }

        uint32_t slot_count;

        memcpy(&slot_count, buffer, sizeof(slot_count));

        // Search for slot in current page
        for (uint32_t slot_id = 0; slot_id < slot_count; slot_id++) {
            if (page_get_slot(buffer, slot_id, &slot) != 0) {
                fprintf(stderr, "error readin slot\n");
                return 1;
            }

            // Verify slot is active and user id matches
            if (slot.user.id == user_id && slot.active == 1) {
                result->page_id = page_id;
                result->slot_index = slot_id;
                result->slot = slot;

                return 0;
            }
        }
    }

    return 1;
}


int update_user_age(struct pager *pager, int user_id, int new_age) {
    // Validate age
    if (new_age <= 0) {
        fprintf(stderr, "invalid age\n");
        return 1;
    }
    
    // Find the user
    struct search_result result;

    if (find_user(pager, user_id, &result) != 0) {
        fprintf(stderr, "user does not exist\n");
        return 1;
    }

    // Update user age
    unsigned char buffer[PAGE_SIZE];

    result.slot.user.age = new_age;

    if (read_page(pager, result.page_id, buffer) != 0) {
        fprintf(stderr, "error reading page\n");
        return 1;
    }

    if (page_write_slot(buffer, result.slot_index, &result.slot) != 0) {
        fprintf(stderr, "could not write slot\n");
        return 1;
    }

    if (write_page(pager, result.page_id, buffer) != 0) {
        fprintf(stderr, "could not write page to disk\n");
        return 1;
    }

    return 0;
}


int delete_user(struct pager *pager, int user_id) {
    struct search_result result;

    // Find user
    if (find_user(pager, user_id, &result) != 0) {
        fprintf(stderr, "could not find user or user no longer exists\n");
        return 1;
    }

    // Delete user
    unsigned char buffer[PAGE_SIZE];

    result.slot.active = 0;

    if (read_page(pager, result.page_id, buffer) != 0) {
        fprintf(stderr, "could not read page\n");
        return 1;
    }

    if (page_write_slot(buffer, result.slot_index, &result.slot) != 0) {
        fprintf(stderr, "could not write slot\n");
        return 1;
    }

    if (write_page(pager, result.page_id, buffer) != 0) {
        fprintf(stderr, "could not write page to disk\n");
        return 1;
    }

    return 0;
}


int get_all_users(struct pager *pager) {
    bool found_user = false;

    for (uint32_t page_index = 1; page_index < pager->page_count; page_index++) {
        unsigned char buffer[PAGE_SIZE];

        if (read_page(pager, page_index, buffer) != 0) {
            fprintf(stderr, "error readin page\n");
            return 1;
        }

        uint32_t slot_count;
        memcpy(&slot_count, buffer, sizeof(slot_count));

        for (uint32_t slot_index = 0; slot_index < slot_count; slot_index++) {
            struct slot slot;

            if (page_get_slot(buffer, slot_index, &slot) != 0) {
                fprintf(stderr, "error getting slot\n");
                return 1;
            }

            if (!slot.active) continue;

            found_user = true;

            printf("%d | %s | %d\n", slot.user.id, slot.user.name, slot.user.age);
        }
    }

    if (!found_user) {
        printf("Database is empty\n");
    }

    return 0;
}


int initialize_database(const char *filename) {
    int fd = open(filename, O_CREAT | O_WRONLY | O_EXCL, 0644);

    if (fd == -1) {
        if (errno == EEXIST) {
            return 2;
        }

        perror("open");

        return 1;
    }

    struct db_header header = {
        .magic = {0x4D, 0x59, 0x44, 0x42},
        .version = DATABASE_VERSION,
        .next_id = 1
    };

    unsigned char buffer[PAGE_SIZE] = {0};

    memcpy(buffer, &header, sizeof(header));

    struct pager pager = {
        .fd = fd,
        .page_count = 0
    };

    if (allocate_page(&pager, buffer) != 0) {
        close(fd);
        unlink(filename);
        return 1;
    }

    close(fd);

    return 0;
}


int open_database(struct pager *pager, const char *filename) {
    // Open database file
    int fd = open(filename, O_RDWR);

    if (fd == -1) {
        perror("open");
        return 1;
    }

    // Derive page count
    struct stat file_info;

    if (fstat(fd, &file_info) == -1) {
        perror("fstat");
        close(fd);
        return 1;
    }

    if (file_info.st_size < PAGE_SIZE || file_info.st_size % PAGE_SIZE != 0) {
        close(fd);
        return 1;
    }

    // Validate database
    uintmax_t page_count = file_info.st_size / PAGE_SIZE;

    if (page_count > UINT32_MAX) {
        fprintf(stderr, "database exceeds page limit\n");
        close(fd);
        return 1;
    }

    struct pager loaded_pager = {
        .fd = fd,
        .page_count = (uint32_t)page_count
    };

    unsigned char buffer[PAGE_SIZE];

    if (read_page(&loaded_pager, 0, buffer) != 0) {
        close(fd);
        return 1;
    }
    
    struct db_header header;
    memcpy(&header, buffer, sizeof(header));

    uint8_t magic[] = {0x4D, 0x59, 0x44, 0x42};

    if (memcmp(header.magic, magic, sizeof(magic)) != 0 || header.version != DATABASE_VERSION) {
        fprintf(stderr, "incorrect filetype or version\n");
        close(fd);
        return 1;
    }

    next_id = header.next_id;
    *pager = loaded_pager;

    return 0;
}

int close_database(struct pager *pager) {
    int fd = pager->fd;
    pager->fd = -1;
    
    if (close(fd) != 0) {
        perror("close");
        
        return 1;
    }

    return 0;
}