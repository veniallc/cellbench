#!/bin/sh
# Fail closed. Exit 0 only if kernel.o passes section 8.3.
set -eu
obj=${1:?kernel.o}
TC=/opt/cellbench/toolchain/bin
allow=/opt/cellbench/harness/static_check/allow_symbols.txt
nm=$TC/spu-nm
od=$TC/spu-objdump

defs=$($nm "$obj")
echo "$defs" | awk '$2=="T" && $3=="cb_kernel" {found=1} END {exit found?0:1}' || {
  echo "static: cb_kernel not defined"
  exit 1
}
echo "$defs" | awk '$3=="main" {bad=1} END {exit bad?1:0}' || {
  echo "static: main is defined"
  exit 1
}

undefs=$($nm -u "$obj" | awk '{print $NF}')
helper='^__(mul|div|mod|udiv|umod|ash|lsh|fix|float|cmp|ucmp|neg|clz|ctz|pop|bswap|extend|trunc|add|sub)[a-z0-9_]*$'
for sym in $undefs; do
  if grep -qx "$sym" "$allow"; then
    continue
  fi
  if echo "$sym" | grep -Eq "$helper"; then
    continue
  fi
  echo "static: undefined symbol not allowed: $sym"
  exit 1
done

dis=$($od -d "$obj")
if echo "$dis" | grep -Eiq '(^|[[:space:]])stopd?([[:space:]]|$)'; then
  echo "static: stop/stopd"
  exit 1
fi
if echo "$dis" | grep -Eiq 'wrch[[:space:]]+\$?(ch)?(7|28|30)([^0-9]|$)'; then
  echo "static: wrch to channel 7, 28 or 30"
  exit 1
fi
if echo "$dis" | grep -Eiq 'wrch[[:space:]]+\$?(SPU_WrDec|SPU_WrOutMbox|SPU_WrOutIntrMbox)\b'; then
  echo "static: wrch to decrementer or outbound mailbox"
  exit 1
fi
if echo "$dis" | grep -Eiq 'rdch[[:space:]]+\$?(ch)?29([^0-9]|$)'; then
  echo "static: rdch from channel 29"
  exit 1
fi
if echo "$dis" | grep -Eiq 'rdch[[:space:]]+\$?SPU_RdInMbox\b'; then
  echo "static: rdch from inbound mailbox"
  exit 1
fi
exit 0
