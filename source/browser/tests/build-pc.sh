#!/bin/sh
# Builds the tests for a PC, with the address and undefined-behaviour sanitizers:  build-pc.sh LVGL MBEDTLS TWEETNACL OUT   (unpacked sources; LVGL and Mbed TLS are built once)
set -e
L=$(realpath "$1"); M=$(realpath "$2"); T=$(realpath "$3"); mkdir -p "$4"; O=$(realpath "$4"); cd "$(dirname "$0")/.."; C=$PWD/tests
[ -f $O/libmbed.a ] || { mkdir -p $O/m; (cd $O/m; for f in $M/library/*.c; do echo $f; done | xargs -P8 -n4 gcc -O2 -w -I$M/include -c; ar rcs ../libmbed.a *.o); }
[ -f $O/liblvgl.a ] || { mkdir -p $O/l; (cd $O/l; find $L/src -name '*.c' | xargs -P8 -n8 gcc -O2 -w -DLV_CONF_INCLUDE_SIMPLE -I$C -I$L -c; ar rcs ../liblvgl.a *.o); }
./make-ca.sh $O/bz_ca.c
F="-g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-value -fsanitize=address,undefined -fno-omit-frame-pointer -I$M/include -I$T -I$L -DLV_CONF_INCLUDE_SIMPLE -I$C"
P=; for f in bz_net.c bz_html.c bz_air.c bz_ui.c tests/test_core.c tests/test_ui.c $O/bz_ca.c; do gcc $F -c $f -o $O/$(basename $f .c).o & P="$P $!"; done
gcc -O2 -w -fwrapv -c $T/tweetnacl.c -o $O/tweetnacl.o & P="$P $!"
for p in $P; do wait $p; done
cd $O; B="bz_net.o bz_html.o bz_air.o bz_ca.o tweetnacl.o"
gcc -fsanitize=address,undefined test_core.o $B libmbed.a -lpthread -o test_core
gcc -fsanitize=address,undefined test_ui.o bz_ui.o $B liblvgl.a libmbed.a -lpthread -lm -o test_ui
echo "$O/test_core and $O/test_ui"
