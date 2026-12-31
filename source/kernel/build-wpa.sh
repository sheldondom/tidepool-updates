#!/bin/sh
# Small static wpa_supplicant + wpa_cli for the iPod (WPA/WPA2 personal and open networks), built offline in the container.
cd "$(dirname "$0")/.." && exec podman run --rm --network none --security-opt label=disable -v "$PWD":/w -w /w/src/wifi/x -e CCACHE_DIR=/w/build/ccache tidepool-build sh -ec '
T=/w/tc/x/bin/arm-buildroot-linux-musleabihf-; F="-Os -marm -mcpu=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=hard -ffunction-sections -fdata-sections"
[ -f /w/src/wifi/x/out/lib/libnl-genl-3.a ] || { cd libnl-3.11.0; ac_cv_prog_FLEX=true ac_cv_prog_YACC=true ac_cv_prog_BISON=true FLEX=true YACC=true BISON=true ./configure --host=arm-buildroot-linux-musleabihf CC=${T}gcc AR=${T}ar RANLIB=${T}ranlib CFLAGS="$F" --disable-shared --enable-static --disable-cli --disable-debug --prefix=/w/src/wifi/x/out >/tmp/c.log 2>&1 || { tail -20 /tmp/c.log; exit 1; }
make -j4 lib/libnl-3.la lib/libnl-genl-3.la >/tmp/m.log 2>&1 && mkdir -p ../out/lib ../out/include && cp lib/.libs/libnl-3.a lib/.libs/libnl-genl-3.a ../out/lib/ && rm -rf ../out/include/libnl3 && cp -r include ../out/include/libnl3 || { tail -20 /tmp/m.log; exit 1; }; cd ..; }
cd wpa_supplicant-2.11/wpa_supplicant
cat >.config <<C
CONFIG_DRIVER_NL80211=y
CONFIG_LIBNL32=y
CONFIG_CTRL_IFACE=y
CONFIG_BACKEND=file
CONFIG_TLS=internal
CONFIG_INTERNAL_LIBTOMMATH=y
CONFIG_NO_ACCOUNTING=y
CONFIG_NO_RADIUS=y
CONFIG_NO_VLAN=y
CFLAGS += -I/w/src/wifi/x/out/include/libnl3
LIBS += -L/w/src/wifi/x/out/lib
LIBS_p += -L/w/src/wifi/x/out/lib
C
make -j4 CC=${T}gcc EXTRA_CFLAGS="$F -I/w/src/wifi/x/out/include/libnl3" LDFLAGS="-static -Wl,--gc-sections -L/w/src/wifi/x/out/lib" wpa_supplicant wpa_cli >/tmp/w.log 2>&1 || { grep -iE "error|undefined" /tmp/w.log | head -20; tail -5 /tmp/w.log; exit 1; }
mkdir -p /w/src/wifi/out; for b in wpa_supplicant wpa_cli; do ${T}strip -o /w/src/wifi/out/$b $b; done'
