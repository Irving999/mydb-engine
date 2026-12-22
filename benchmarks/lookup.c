#define _POSIX_C_SOURCE 200809L
#include "database.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { HITS = 512, MISSES = 64, ROUNDS = 5 };

static double now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) exit(1);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static double measure(struct pager *pager, const int *ids, int count, int hit) {
    double samples[ROUNDS];
    // One untimed pass warms the file cache and validates every query.
    for (int round = -1; round < ROUNDS; round++) {
        double start = now();
        for (int i = 0; i < count; i++) {
            struct search_result result;
            int rc = find_user(pager, ids[i], &result);
            if (hit ? (rc || result.slot.user.id != ids[i] ||
                       result.slot.user.age != 20 + ids[i] % 60) : rc != 1) {
                fprintf(stderr, "wrong result for ID %d\n", ids[i]);
                exit(1);
            }
        }
        double elapsed = now() - start;
        if (round < 0) continue;
        int j = round;
        while (j > 0 && samples[j - 1] > elapsed) {
            samples[j] = samples[j - 1];
            j--;
        }
        samples[j] = elapsed;
    }
    return samples[ROUNDS / 2] * 1e6 / count;
}

int main(int argc, char **argv) {
    if (argc != 4) return 1;
    const char *path = argv[2];
    int rows = atoi(argv[3]);
    if (rows < 1 || rows > 10000000) return 1;
    struct pager pager;
    if (!strcmp(argv[1], "seed")) {
        if (initialize_database(path) || open_database(&pager, path)) return 1;
        for (int i = 1; i <= rows; i++) {
            if (create_user(&pager, "Alice", 20 + i % 60)) return 1;
        }
        return close_database(&pager);
    }

    if (open_database(&pager, path)) return 1;
    int hits[HITS], misses[MISSES];
    uint32_t seed = 42;
    for (int i = 0; i < HITS; i++) {
        seed = 1664525u * seed + 1013904223u;
        hits[i] = 1 + seed % rows;
    }
    for (int i = 0; i < MISSES; i++) misses[i] = rows + 1 + i;
    double hit = measure(&pager, hits, HITS, 1);
    double miss = measure(&pager, misses, MISSES, 0);
    if (close_database(&pager)) return 1;
    printf("%.6f %.6f\n", hit, miss);
    return 0;
}
