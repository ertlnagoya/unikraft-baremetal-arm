#!/usr/bin/env python3
"""insn-profile.py — collect executed instruction counts per function, and compare Unikraft and native

  python3 tools/insn-profile.py uk <insncount output> <nm -n output>      > per-function table
  python3 tools/insn-profile.py native <callgrind_annotate output>       > per-function table
  python3 tools/insn-profile.py compare <uk table> <native table> [top N]

uk: assign the "TB start address, instruction count, execution count" lines from the QEMU TCG plugin (tools/insncount.so)
    to nm text symbols (T/t/W/w). Assumes a TB does not cross function boundaries (since it ends with a branch,
    this holds in most cases).
native: valgrind --tool=callgrind results printed with callgrind_annotate --inclusive=no
    (user space only; kernel instructions are not included).
Table format is "instruction count<TAB>function name". compare matches by function name and prints in order of largest difference.
Functions with the same role but different names in glibc vs musl/Unikraft (e.g. memcpy implementations) are also summed by category (group).
"""
import bisect
import re
import sys
from collections import defaultdict


def load_nm(path):
    syms = []
    for line in open(path):
        p = line.split()
        if len(p) >= 3 and p[1] in "TtWw":
            syms.append((int(p[0], 16), p[2]))
    syms.sort()
    return [a for a, _ in syms], [n for _, n in syms]


def uk_table(ic_path, nm_path):
    addrs, names = load_nm(nm_path)
    per = defaultdict(int)
    for line in open(ic_path):
        if line.startswith("#"):
            continue
        a, n, c = line.split()
        a = int(a, 16)
        i = bisect.bisect_right(addrs, a) - 1
        name = names[i] if i >= 0 else "?"
        per[name] += int(n) * int(c)
    return per


def native_table(path):
    per = defaultdict(int)
    for line in open(path):
        m = re.match(r"\s*([\d,]+)\s+(?:\(\s*[\d.]+%\)\s+)?(\S.*?)\s*$", line)
        if not m or ":" not in m.group(2):
            continue
        n = int(m.group(1).replace(",", ""))
        fn = m.group(2).rsplit(":", 1)[1].split(" ")[0]
        per[normalize(fn)] += n
    return per


def normalize(fn):
    """Align callgrind and glibc names to the Unikraft (musl) names.
    Merge "name'2" split by recursion into one, and turn glibc aliases (__GI_memcpy, __memcpy_generic, bcmp,
    __strlen_asimd, etc.) into memcpy, memcmp, strlen"""
    fn = re.sub(r"'\d+$", "", fn)
    fn = re.sub(r"^__GI_", "", fn)
    m = re.match(r"^__(mem\w+?|str\w+?)_(generic|simd|asimd|aarch64\w*|thunderx\w*|falkor|"
                 r"a64fx|sve|mops|zva\w*|oryon\w*|kunpeng|emag|nosimd)$", fn)
    if m:
        fn = m.group(1)
    return {"bcmp": "memcmp", "__memcpy_chk": "memcpy", "__memmove_chk": "memmove",
            "__memset_chk": "memset"}.get(fn, fn)


GROUPS = [
    ("memcpy/memmove", re.compile(r"^(memcpy|memmove)$")),
    ("memset", re.compile(r"^memset$")),
    ("memcmp", re.compile(r"^memcmp$")),
    ("strings (str*/mem* other)", re.compile(r"^(str|mem)")),
    # Allocator: libc, TLSF and ukalloc functions. Anchored at start and end so as not to pick up SQLite functions whose names only partially match (freeSpace,
    # sqlite3_free, sqlite3MemMalloc, etc.)
    ("malloc/free (libc, TLSF, ukalloc)", re.compile(
        r"^(malloc|free|realloc|calloc|aligned_alloc|posix_memalign|memalign)$|"
        r"^(__libc_|_int_|tcache|arena_|sysmalloc|unlink_chunk|malloc_consolidate|"
        r"tlsf_|bbuddy_|uk_alloc|uk_malloc|uk_free|uk_realloc|uk_calloc|uk_memalign|uk_posix_memalign|uk_palloc|uk_pfree)|"
        r"^(malloc_ex|free_ex|realloc_ex|calloc_ex|memalign_ex|process_area|get_new_area|add_new_area|"
        r"find_suitable_block|insert_block|extract_block|merge_prev|merge_next|split_block|mapping_)")),
    ("sqlite3 / speedtest1", re.compile(
        r"^(sqlite3|speedtest|testset_|vdbe|btree|pager|pcache|balance|freeSpace|Sqlite)|"
        r"^[a-z]+[A-Z]")),
]


def group_of(fn):
    for g, rx in GROUPS:
        if rx.search(fn):
            return g
    return "other"


def write_table(per):
    for fn, n in sorted(per.items(), key=lambda x: -x[1]):
        print(f"{n}\t{fn}")


def read_table(path):
    per = {}
    for line in open(path):
        n, fn = line.rstrip("\n").split("\t", 1)
        per[fn] = int(n)
    return per


def compare(uk_path, nat_path, top):
    uk, nat = read_table(uk_path), read_table(nat_path)
    tu, tn = sum(uk.values()), sum(nat.values())
    print(f"total  uk={tu:,}  native={tn:,}  diff={tu - tn:+,} ({(tu / tn - 1) * 100:+.1f}%)")
    print("\n## groups (uk, native, diff, share of total diff)")
    gu, gn = defaultdict(int), defaultdict(int)
    for fn, n in uk.items():
        gu[group_of(fn)] += n
    for fn, n in nat.items():
        gn[group_of(fn)] += n
    for g in sorted(set(gu) | set(gn), key=lambda g: -(gu[g] - gn[g])):
        d = gu[g] - gn[g]
        print(f"{g:40s} {gu[g]:>15,} {gn[g]:>15,} {d:>+15,} {d / (tu - tn) * 100:6.1f}%")
    print(f"\n## functions by |diff| (top {top})")
    rows = []
    for fn in set(uk) | set(nat):
        rows.append((uk.get(fn, 0) - nat.get(fn, 0), fn))
    rows.sort(key=lambda x: -abs(x[0]))
    for d, fn in rows[:top]:
        print(f"{fn:40s} {uk.get(fn, 0):>15,} {nat.get(fn, 0):>15,} {d:>+15,}")


def main():
    mode = sys.argv[1]
    if mode == "uk":
        write_table(uk_table(sys.argv[2], sys.argv[3]))
    elif mode == "native":
        write_table(native_table(sys.argv[2]))
    elif mode == "compare":
        compare(sys.argv[2], sys.argv[3], int(sys.argv[4]) if len(sys.argv) > 4 else 40)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
