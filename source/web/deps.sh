#!/bin/bash
# Builds the libraries NetSurf needs, static, for the iPod (ARMv6).  deps.sh TARBALLS WORK CROSS-PREFIX
set -euo pipefail
DL=$(realpath "$1"); mkdir -p "$2"; W=$(realpath "$2"); X=$3; HERE=$(dirname "$(readlink -f "$0")"); P=$W/inst; S=$W/src; mkdir -p $S $P
(cd $DL && sha256sum -c --quiet $HERE/SOURCES)
HOST=arm-buildroot-linux-musleabihf; J=${J:-$(nproc)}
export CFLAGS="-Os -marm -mcpu=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=hard -ffunction-sections -fdata-sections" PKG_CONFIG_LIBDIR=$P/lib/pkgconfig PKG_CONFIG_PATH=
export CPPFLAGS="-I$P/include" LDFLAGS="-L$P/lib"
un() { [ -d $S/$1 ] || tar -C $S -xf $DL/$2; cd $S/$1; }
T="CC=${X}gcc AR=${X}ar RANLIB=${X}ranlib STRIP=${X}strip"
conf() { ./configure --host=$HOST --prefix=$P --disable-shared --enable-static $T "$@" >/dev/null; make -j$J >/dev/null 2>$W/err || { tail -30 $W/err; exit 1; }; make install >/dev/null 2>&1; }
ok() { touch $W/$1.ok; echo "$1 done"; }
[ -f $W/z.ok ] || { un zlib-1.3.1 zlib-1.3.1.tar.gz; CC=${X}gcc AR=${X}ar RANLIB=${X}ranlib ./configure --static --prefix=$P >/dev/null; make -j$J libz.a >/dev/null; make install >/dev/null; ok z; }
[ -f $W/png.ok ] || { un libpng-1.6.50 libpng-1.6.50.tar.xz; conf --disable-tools; ok png; }
[ -f $W/jpeg.ok ] || { un libjpeg-turbo-3.1.2 libjpeg-turbo-3.1.2.tar.gz; cmake -S . -B b -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=armv6 -DCMAKE_C_COMPILER=${X}gcc -DCMAKE_BUILD_TYPE=Release -DENABLE_SHARED=0 -DWITH_SIMD=0 -DWITH_TURBOJPEG=0 -DCMAKE_INSTALL_PREFIX=$P -DCMAKE_INSTALL_LIBDIR=lib >/dev/null; make -C b -j$J jpeg-static >/dev/null; cmake --install b >/dev/null 2>&1 || { cp b/libjpeg.a $P/lib/; cp b/jconfig.h src/jpeglib.h src/jmorecfg.h src/jerror.h $P/include/; cp b/pkgscripts/libjpeg.pc $P/lib/pkgconfig/; }; ok jpeg; }
[ -f $W/webp.ok ] || { un libwebp-1.6.0 libwebp-1.6.0.tar.gz; conf --disable-libwebpmux --disable-libwebpdemux --disable-png --disable-jpeg --disable-gl --disable-sdl; ok webp; }
[ -f $W/expat.ok ] || { un expat-2.7.3 expat-2.7.3.tar.xz; conf --without-xmlwf --without-examples --without-tests --without-docbook; ok expat; }
[ -f $W/ft.ok ] || { un freetype-2.14.1 freetype-2.14.1.tar.xz; conf --with-zlib=no --with-png=no --with-bzip2=no --with-harfbuzz=no --with-brotli=no; ok ft; }
[ -f $W/ssl.ok ] || { un openssl-3.5.4 openssl-3.5.4.tar.gz; CC=gcc ./Configure linux-armv4 --cross-compile-prefix=$X --prefix=$P --libdir=lib --openssldir=/nowhere no-shared no-tests no-apps no-docs no-engine no-dso no-module no-legacy no-dtls no-srp no-psk no-ssl3 no-comp no-cms no-ts no-ocsp no-ct no-quic no-idea no-seed no-rc2 no-rc4 no-rc5 no-md4 no-mdc2 no-whirlpool no-camellia no-cast no-bf no-aria no-sm2 no-sm3 no-sm4 no-siphash no-gost no-ml-dsa no-slh-dsa no-ui-console $CFLAGS >/dev/null; make -j$J build_libs >/dev/null 2>$W/err || { tail -30 $W/err; exit 1; }; make install_dev >/dev/null 2>&1; ok ssl; }
[ -f $W/curl.ok ] || { un curl-8.17.0 curl-8.17.0.tar.xz; conf --with-openssl=$P --with-zlib=$P --without-libpsl --without-brotli --without-zstd --without-nghttp2 --without-libidn2 --without-librtmp --disable-manual --disable-ldap --disable-ftp --disable-file --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap --disable-smb --disable-smtp --disable-gopher --disable-mqtt --disable-rtsp --disable-ntlm --disable-unix-sockets --disable-docs --enable-threaded-resolver --without-ca-bundle --without-ca-path --disable-netrc LIBS="-latomic"; ok curl; }
