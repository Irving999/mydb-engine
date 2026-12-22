CC = gcc
CFLAGS = -Wall -Wextra -Wpedantic -g

.PHONY: test clean benchmark

# Build database executable
db: main.c database.c database.h pager.c pager.h page.c page.h storage_format.h index.c index.h btree.c btree.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

# Build test executables
tests/pager_test: tests/pager_test.c pager.c pager.h storage_format.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

tests/page_test: tests/page_test.c page.c page.h storage_format.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

tests/database_test: tests/database_test.c database.c database.h pager.c pager.h page.c page.h storage_format.h index.c index.h btree.c btree.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

tests/btree_test: tests/btree_test.c btree.c btree.h storage_format.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

tests/index_test: tests/index_test.c index.c index.h btree.c btree.h pager.c pager.h storage_format.h
	$(CC) $(CFLAGS) $(filter %.c,$^) -o $@

# Run all tests
test: tests/pager_test tests/page_test tests/database_test tests/btree_test tests/index_test
	./tests/pager_test
	./tests/page_test
	./tests/database_test
	./tests/btree_test
	./tests/index_test

# Remove build artifacts
clean:
	rm -f db tests/pager_test tests/page_test tests/database_test tests/btree_test tests/index_test *.o tests/*.o

benchmark:
	CC="$(CC)" sh benchmarks/lookup.sh
