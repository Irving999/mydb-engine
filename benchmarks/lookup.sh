#!/bin/sh
set -eu
base=$(git rev-parse --verify refs/heads/b-tree)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git archive "$base" database.c database.h page.c page.h pager.c pager.h storage_format.h > "$tmp/base.tar"
tar -xf "$tmp/base.tar" -C "$tmp"

compile() {
    "${CC:-gcc}" -O2 -std=gnu11 -Wall -Wextra -Wpedantic benchmarks/lookup.c "$@"
}
compile -I"$tmp" "$tmp/database.c" "$tmp/page.c" "$tmp/pager.c" -o "$tmp/linear"
compile -I. database.c page.c pager.c index.c btree.c -o "$tmp/indexed"

echo "Linear: b-tree $base | Indexed: working tree"
echo "Median us/lookup, 5 warm rounds of 512 hits and 64 misses each"
echo "    rows   scan hit  index hit   speedup  scan miss index miss   speedup"
for n in 100 1000 10000 100000; do
    file="$tmp/$n.db"
    "$tmp/linear" seed "$file" "$n"
    scan=$("$tmp/linear" run "$file" "$n")
    tree=$("$tmp/indexed" run "$file" "$n")
    echo "$n $scan $tree" | awk '{
        printf "%8d %10.3f %10.3f %8.2fx %10.3f %10.3f %8.2fx\n", $1,$2,$4,$2/$4,$3,$5,$3/$5
    }'
done
