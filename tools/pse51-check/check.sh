#!/bin/bash
# Source-level check of the PSE51 functions against Unikraft and lib-musl.
# For each function: the musl source file that defines it, whether lib-musl
# compiles that file, the system calls the file uses, and which of them no
# Unikraft library defines (those return -ENOSYS through syscall_shim).
# It does not run anything; stubs and partial implementations must be read by hand.
#
# usage: check.sh UNIKRAFT_DIR LIB_MUSL_DIR MUSL_SRC_DIR [functions.txt]

U=$1; L=$2; M=$3; F=${4:-$(dirname "$0")/functions.txt}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
grep -rhE "UK_[A-Z_]*SYSCALL_(R_E_|E_|R_)?DEFINE\(" "$U/lib" "$(dirname "$L")" \
  | grep -v "#define" | sed -E 's/.*DEFINE\(([^,]*,)? *([a-z_0-9]+).*/\2/' | sort -u > "$T/sys"
cat "$L"/Makefile.uk.musl.* > "$T/mk"
echo "group|function|musl file|built by lib-musl|syscalls used|syscalls not in Unikraft"
while read -r g fs; do for f in $fs; do
  file=$(grep -rlE "^[A-Za-z_].*[ *(]_?_?$f\)?\(|weak_alias *\(.*, *$f\)" "$M/src" --include='*.[cs]' 2>/dev/null \
         | grep -v "/x86_64/\|/i386/\|/arm/\|/mips\|/powerpc\|/riscv\|/s390x/\|/sh/\|/or1k/\|/m68k/\|/microblaze/" | head -1)
  rel=${file#$M/}; inmk=no; [ -n "$file" ] && grep -q "$rel" "$T/mk" && inmk=yes
  sys=$( [ -n "$file" ] && grep -ohE "SYS_[a-z0-9_]+" "$file" | sed 's/SYS_//' | sort -u | tr '\n' ' ')
  miss=""; for s in $sys; do grep -qx "$s" "$T/sys" || miss="$miss $s"; done
  echo "$g|$f|${rel:--}|$inmk|$sys|$miss"
done; done < "$F"
