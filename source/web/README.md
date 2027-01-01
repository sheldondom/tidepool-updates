# The browser's web engine
NetSurf 3.11 (GPL-2.0) with a front end for Tidepool in `tide/`. It is a program of its own: `ui/tv_web.c` starts it, `tide/tide.h` says how the two talk, and pages arrive as pictures in shared memory. It runs as nobody, cannot write to any file, has no way to `file:` addresses, and is the first to go when memory runs out. When it ends, cookies, pages and permissions are gone.

`build.sh TARBALLS WORK ../tc/x/bin/arm-buildroot-linux-musleabihf-` builds it, with what it changes in NetSurf's own files written out in `build.sh`. Copy the result to `../prebuilt/tidepool-web`; `ui/build-ipod.sh` puts it inside Tidepool (older updaters take no extra files), and the iPod unpacks it next to Tidepool the first time. `TARBALLS` holds the files in `SOURCES` (names and SHA-256):

| File | From | License |
|---|---|---|
| netsurf_3.11.orig.tar.gz | https://download.netsurf-browser.org/netsurf/releases/source-full/netsurf-all-3.11.tar.gz (the same file under another name; also in Ubuntu's archive, pool/universe/n/netsurf) | GPL-2.0, MIT |
| openssl-3.5.4.tar.gz | https://github.com/openssl/openssl/releases | Apache-2.0 (NetSurf allows linking with OpenSSL) |
| curl-8.17.0.tar.xz | https://github.com/curl/curl/releases | curl |
| freetype-2.14.1.tar.xz, libpng-1.6.50.tar.xz | https://downloads.sourceforge.net/project/freetype, https://downloads.sourceforge.net/project/libpng | FTL or GPL-2.0, libpng |
| libjpeg-turbo-3.1.2.tar.gz, libwebp-1.6.0.tar.gz | https://github.com/libjpeg-turbo/libjpeg-turbo/releases, https://storage.googleapis.com/downloads.webmproject.org/releases/webp | IJG and BSD, BSD |
| expat-2.7.3.tar.xz, zlib-1.3.1.tar.gz | https://github.com/libexpat/libexpat/releases, https://github.com/madler/zlib/releases | MIT, zlib |
