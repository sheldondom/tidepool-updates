#!/bin/bash
# Puts Tidepool's kernel changes on the source in src/linux-full. That is https://github.com/n72-linux/linux at the commit in kernel/BASE;
# it is downloaded if it is not there. Does nothing if the changes are already in, and stops if there are other ones.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")/.."; B=$(cat kernel/BASE); L=src/linux-full; P=$PWD/kernel/tidepool-nand.patch
[ -d $L ] || { mkdir -p $L; git -C $L init -q; git -C $L remote add origin https://github.com/n72-linux/linux; git -C $L fetch -q --depth 1 origin "$B"; git -C $L checkout -q FETCH_HEAD; }
[ "$(git -C $L rev-parse HEAD)" = "$B" ] || { echo "$L is not at $B" >&2; exit 1; }
if git -C $L diff HEAD | cmp -s - "$P"; then echo "The changes are already in $L."; exit; fi
[ -z "$(git -C $L status --porcelain)" ] || { echo "$L has other changes; nothing was done" >&2; exit 1; }
git -C $L apply --check "$P"; git -C $L apply "$P"; echo "The changes are in $L."
