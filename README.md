# mydb

I started this project to learn how a database stores records on disk. The first
version of `find_user()` read one page at a time until it found the right ID.
That worked fine for a handful of users. Looking up an ID that didn't exist
meant reading the entire file.

This version adds a persistent B+ tree so a lookup can go straight to the
page and slot containing the record. I kept the original scan on the
[`b-tree` branch](https://github.com/Irving999/mydb-engine/tree/b-tree)
to measure how much the index actually helps.

## Running it

You'll need GCC and Make on a POSIX system. There are no external database
dependencies.

```sh
make
./db
```

Here's a session starting with an empty database.

```text
db > insert Alice 24
User successfully created
db > insert Bob 31
User successfully created
db > update 1 25
User age updated
db > list
1 | Alice | 25
2 | Bob | 31
db > find 2
2 | Bob |31
db > delete 2
User successfully deleted
db > find 2
User does not exist
db > exit
```

IDs are assigned automatically. Names are a single word up to 32 bytes long.
Ages must be positive integers. The `update` command only changes the age.

The program opens `users.db` and `users.db.idx` in the current working
directory. To try it with an empty database without touching existing data,
run the executable from a new directory.

```sh
mkdir demo
(cd demo && ../db)
```

## How a lookup works

Both files use 4 KiB pages. Page zero in each file holds its header.
The database header tracks the next user ID. The index header tells us
which page contains the root of the tree.

For example, suppose the root has one separator, 171, and we run `find 200`.

```text
users.db.idx                  users.db

          [171]
          /   \
     IDs < 171  IDs >= 171
                     |
              ID 200 -> (page 3, slot 29) ---> user record
```

[ID lookup](index.c) uses binary search at each internal node to pick a child.
An ID equal to a separator goes right. At the leaf, another binary search finds
the record's location. [The database](database.c) reads that page and checks
that the slot is active and still holds the requested ID.

A leaf holds up to 340 entries. When it fills up, the next insert splits it
and copies the first ID of the new right leaf into the parent. If the parent
is full too, it splits and moves its middle key up one level. Splitting the
root adds a level to the tree. The in-memory operations are in
[`btree.c`](btree.c), and [`index.c`](index.c) handles writing the pages.

Deleting a user marks the slot inactive. The slot stays in place, so other
records keep their page and slot numbers. The index entry stays around until
the index is rebuilt. The `list` command still scans the data pages.

## Tests and benchmarks

```sh
make test
```

The tests cover page I/O, record operations, splits at every insertion
position, and lookups after closing and reopening a three-level tree.
They also exercise rebuilding a missing or outdated index.

The benchmark compiles the original linear scan and the current working tree
with GCC at `-O2`. It needs a local branch named `b-tree`. On a fresh clone,
create it once before running the benchmark.

```sh
git branch b-tree origin/b-tree
make benchmark
```

Both versions use the same temporary database and query IDs. Each round
includes 512 successful lookups and 64 misses. The numbers below are from
one run, in microseconds per successful lookup, using the median of five
rounds after warming the filesystem cache.

| Users | Linear scan | B+ tree |
| ---: | ---: | ---: |
| 100 | 0.377 | 0.568 |
| 1,000 | 2.404 | 0.879 |
| 10,000 | 22.486 | 0.918 |
| 100,000 | 163.609 | 0.857 |

At 100 users, the scan won. Most records fit on the first data page, and
following the index costs an extra read. At 100,000 users the indexed lookup
was about 191 times faster on this run. These timings exclude index construction,
inserts, and cold-cache reads.

## Limitations

- There's one fixed record layout for users, and the CLI supports one process
  at a time. There is no file locking.
- Writes across the two files aren't atomic. Opening the database rebuilds a
  missing index or one whose database identity or next ID no longer matches.
  A crash during a write can still leave damaged pages.
- Deleted slots aren't reused. The files can keep growing even if the number
  of active users stays the same.
- Pages store native C structs, so the file format depends on the platform's
  byte order and struct layout.

## Project history

I wrote the [original version](https://github.com/Irving999/mydb) independently,
including the pager, record storage, and linear search. I used AI assistance
to implement the B+ tree, integrate it with the database, and develop the
tests and benchmarks for the indexed version.
