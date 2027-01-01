# Tidepool updates

Signed updates for Tidepool, a small touch interface with Linux for the iPod touch 2G (N72). The iPod fetches the latest release by itself: Settings, Software update. It installs only what carries the owner's signature.

No Apple or Broadcom firmware is included. The iPod uses its own copies.

## Source code and licenses
| Part | License | Source |
|---|---|---|
| Linux kernel (in `system`) | GPL-2.0 | https://github.com/n72-linux/linux at the commit in `source/kernel/BASE`, with `source/kernel/tidepool-nand.patch` and `source/kernel/config-tidepool-rw` |
| BusyBox, kexec-tools (in `system`) | GPL-2.0 | https://git.alpinelinux.org/aports (Alpine Linux armhf packages), https://github.com/n72-linux/n72-alpine |
| musl, dropbear, zlib, xz, zstd, skalibs, utmps | MIT, zlib, 0BSD, BSD, ISC | the same Alpine packages |
| n72 tools and startup files | MIT | https://github.com/n72-linux |
| wpa_supplicant 2.11, libnl 3.11 | BSD, LGPL-2.1 | https://w1.fi, https://github.com/thom311/libnl, build script in `source/kernel/build-wpa.sh` |
| `n72-player`: FFmpeg 7.1.2 | LGPL-2.1+ | https://ffmpeg.org/releases/ffmpeg-7.1.2.tar.xz, with everything in `source/player` to rebuild it |
| `tidepool`: LVGL 9.2.2, Mbed TLS 3.6.8, TweetNaCl, Noto fonts | MIT, Apache-2.0, public domain, OFL-1.1 | https://github.com/lvgl/lvgl, https://github.com/Mbed-TLS/mbedtls, https://tweetnacl.cr.yp.to, https://github.com/notofonts |
| `tidepool`, browser: stb_image, Mozilla's certificate list (unchanged, from certifi), AirPlay after pyatv | MIT or public domain, MPL-2.0, MIT | https://github.com/nothings/stb, https://github.com/certifi/python-certifi, https://github.com/postlund/pyatv |
| `tidepool`, web pages: NetSurf 3.11 as a separate program (`tidepool-web`, carried inside), with OpenSSL, curl, FreeType, libpng, libjpeg-turbo, libwebp, expat, zlib | GPL-2.0, and the licenses in `source/web/README.md` | `source/web`: the front end, every change, and where each part comes from |

## Building from this source
Run everything in `source/`. It needs podman and git.
1. `podman build -t tidepool-build build/`, then `podman build -t tidepool-kernel kernel/`.
2. Unpack the compiler [armv6-eabihf musl stable-2025.08-1](https://toolchains.bootlin.com/downloads/releases/toolchains/armv6-eabihf/tarballs/armv6-eabihf--musl--stable-2025.08-1.tar.xz) so that `tc/x/bin/` holds its programs.
3. Kernel: `kernel/apply.sh`, then `kernel/build-rw.sh`. Result: `src/kbuild/o-rw/arch/arm/boot/zImage`.
4. Player: unpack FFmpeg 7.1.2 as `src/ffmpeg/ffmpeg-7.1.2`, then `player/build-ffmpeg.sh` and `player/build.sh`.
5. Wi-Fi programs: unpack `libnl-3.11.0` and `wpa_supplicant-2.11` in `src/wifi/x`, then `kernel/build-wpa.sh`.
6. Web engine: see `web/README.md`.
