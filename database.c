#include "database.h"
#include "index.h"
#include <stdlib.h>
#include <limits.h>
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

// Stored in unused space on the index header page. A zero next_id means
// the build did not finish or this index has never been bound to a database.
struct index_stamp {
    uint64_t device;
    uint64_t inode;
    uint32_t next_id;
};

struct database_state {
    struct index users;
    struct index_stamp stamp;
};

static int save_stamp(struct database_state *db) {
    unsigned char page[PAGE_SIZE];
    if (read_page(&db->users.pager, 0, page)) return 1;
    memcpy(page + sizeof(struct index_header), &db->stamp, sizeof(db->stamp));
    return write_page(&db->users.pager, 0, page);
}

static int build_index(struct pager *pager) {
    struct database_state *db = pager->database;
    for (uint32_t id = 1; id < pager->page_count; id++) {
        unsigned char page[PAGE_SIZE];
        if (read_page(pager, id, page)) return 1;
        struct page_header header;
        memcpy(&header, page, sizeof(header));
        for (uint32_t i = 0; i < header.slot_count; i++) {
            struct slot slot;
            if (page_get_slot(page, i, &slot)) return 1;
            if (!slot.active) continue;
            struct index_entry entry = {slot.user.id, id, i};
            if (index_insert(&db->users, entry) != INDEX_OK) return 1;
        }
    }
    return save_stamp(db);
}

static int rebuild_index(struct pager *pager, const char *path) {
    struct index *users = &pager->database->users;
    size_t length = strlen(path) + 32;
    char *temp = malloc(length);
    if (!temp) return 1;
    snprintf(temp, length, "%s.build-%ld", path, (long)getpid());
    int failed = 1;
    if (initialize_index(temp) == 0) {
        if (open_index(users, temp) == 0) {
            if (!build_index(pager) && rename(temp, path) == 0) {
                failed = 0;
            } else {
                close_index(users);
            }
        }
        if (failed) unlink(temp);
    }
    free(temp);
    return failed;
}

static int attach_index(struct pager *pager, const char *path) {
    struct database_state *db = pager->database;
    struct stat info;
    if (stat(path, &info)) {
        if (errno != ENOENT) return 1;
        return rebuild_index(pager, path);
    }
    if (open_index(&db->users, path)) return 1;
    unsigned char page[PAGE_SIZE];
    if (read_page(&db->users.pager, 0, page)) {
        close_index(&db->users);
        return 1;
    }
    struct index_stamp saved;
    memcpy(&saved, page + sizeof(struct index_header), sizeof(saved));
    if (saved.device == db->stamp.device && saved.inode == db->stamp.inode &&
        saved.next_id == db->stamp.next_id) return 0;

    if (close_index(&db->users)) return 1;
    return rebuild_index(pager, path);
}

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

    struct database_state *db = pager->database;
    uint32_t id = db->stamp.next_id;
    if (!id || id > INT_MAX) return 1;

    struct slot slot = {.active = 1, .user = {.id = (int)id, .age = age}};
    strcpy(slot.user.name, name);

    uint32_t page_id = pager->page_count - 1;
    unsigned char page[PAGE_SIZE] = {0};
    if (page_id && read_page(pager, page_id, page)) return 1;
    if (!page_id) page_id = 1;
    enum page_insert_status status = page_insert_slot(page, &slot);
    if (status == PAGE_INSERT_FULL) {
        if (pager->page_count == UINT32_MAX) return 1;
        page_id = pager->page_count;
        memset(page, 0, sizeof(page));
        status = page_insert_slot(page, &slot);
    }
    if (status != PAGE_INSERT_OK) return 1;

    struct page_header header;
    memcpy(&header, page, sizeof(header));
    struct index_entry entry = {id, page_id, header.slot_count - 1};

    // Reserve the ID first. Until the stamp advances, reopening rebuilds
    // the index if a write fails. Never publish a row without its mapping.
    uint32_t next_id = id + 1;
    if (lseek(pager->fd, offsetof(struct db_header, next_id), SEEK_SET) == -1 ||
        write(pager->fd, &next_id, sizeof(next_id)) != sizeof(next_id)) return 1;
    db->stamp.next_id = next_id;
    if (index_insert(&db->users, entry) != INDEX_OK) return 1;
    if (page_id == pager->page_count) {
        if (allocate_page(pager, page)) return 1;
    } else if (write_page(pager, page_id, page)) {
        return 1;
    }
    if (save_stamp(db)) {
        fprintf(stderr, "user saved, index will need rebuilding on reopen\n");
    }
    return 0;
}

int find_user(struct pager *pager, int user_id, struct search_result *result) {
    struct index_entry entry;
    if (user_id <= 0 ||
        index_find(&pager->database->users, user_id, &entry) != INDEX_OK) return 1;

    unsigned char page[PAGE_SIZE];
    struct slot slot;
    if (!entry.page_id || read_page(pager, entry.page_id, page) ||
        page_get_slot(page, entry.slot_index, &slot)) return 1;

    // Soft deletes leave the location intact. Check the row before returning it.
    if (slot.active != 1 || slot.user.id != user_id) return 1;
    *result = (struct search_result){entry.page_id, entry.slot_index, slot};
    return 0;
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

    struct database_state *db = calloc(1, sizeof(*db));
    size_t length = strlen(filename) + sizeof(".idx");
    char *path = malloc(length);
    if (!db || !path) {
        free(db);
        free(path);
        close(fd);
        return 1;
    }
    snprintf(path, length, "%s.idx", filename);
    db->stamp.device = file_info.st_dev;
    db->stamp.inode = file_info.st_ino;
    db->stamp.next_id = header.next_id;
    loaded_pager.database = db;
    int failed = attach_index(&loaded_pager, path);
    free(path);
    if (failed) {
        free(db);
        close(fd);
        return 1;
    }
    *pager = loaded_pager;

    return 0;
}

int close_database(struct pager *pager) {
    if (!pager->database) return 1;
    int failed = close_index(&pager->database->users);
    free(pager->database);
    pager->database = NULL;
    if (close(pager->fd)) failed = 1;
    pager->fd = -1;
    return failed;
}
