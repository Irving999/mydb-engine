#ifndef INDEX_H
#define INDEX_H

#define INDEX_VERSION 1
#define INDEX_MAGIC 0x4D594958u

struct index_header {
    uint32_t magic;
    uint32_t version;
    uint32_t root_page_id;
};

struct index {
    struct pager pager;
    uint32_t root_page_id;
};

int initialize_index(const char *filename);

int open_index(struct index *index, const char *filename);

int close_index(struct index *index);

#endif