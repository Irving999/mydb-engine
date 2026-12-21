#ifndef STORAGE_FORMAT_H
#define STORAGE_FORMAT_H

#define PAGE_SIZE 4096
#define DATABASE_VERSION 3

#include <stdint.h>

struct db_header {
    uint8_t magic[4];
    uint16_t version;
    uint32_t next_id;
};

struct page_header {
    uint32_t slot_count;
};

struct user {
    int id;
    char name[33];
    int age;
};

struct slot {
    struct user user;
    uint8_t active;
};

#endif