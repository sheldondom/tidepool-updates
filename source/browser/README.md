# TV browser

An app for Tidepool: a home page with tiles like a smart TV's, web pages as text and pictures, and "Play on TV", which sends a page's video to an Apple TV or another AirPlay TV. The TV fetches the video itself; the iPod only starts, pauses and stops it.

It is not in Tidepool's menu yet. That takes a change in Tidepool's own interface, described below.

## What it can and cannot do
- Pages are read without scripts and styles. News, Wikipedia, forums and search work; YouTube, Netflix and web apps do not. There are no cookies, so no signing in.
- Pictures: JPEG, PNG, GIF (the first frame). Not WebP, AVIF or SVG.
- Videos it can send: plain `.mp4`, `.m4v`, `.mov` and `.m3u8` addresses, in links, `<video>`, page information or scripts. Not protected (DRM) video.
- The sound and picture are only on the TV. Nothing is played on the iPod, and its screen is not mirrored.
- Apple TVs with tvOS 10.2 to 12 use an older kind of pairing that is not here.

## Files
| File | What it does |
|---|---|
| `bz.h` | everything shared; `bz_open()` is all Tidepool needs |
| `bz_net.c` | addresses, HTTP and HTTPS (Mbed TLS) |
| `bz_html.c` | HTML to a flat list of things to draw |
| `bz_air.c` | finding TVs, pairing, playing (Mbed TLS, TweetNaCl) |
| `bz_ui.c` | the screens (LVGL 9.2) |
| `ca.pem`, `make-ca.sh` | the certificate authorities it trusts, made into `bz_ca.c` |

## Putting it in Tidepool
1. Run `make-ca.sh` and compile the four `bz_*.c` files and `bz_ca.c` with LVGL's, Mbed TLS's and TweetNaCl's headers in reach. Tidepool already contains all three libraries.
2. LVGL needs `LV_USE_LABEL`, `LV_USE_TEXTAREA`, `LV_USE_KEYBOARD`, `LV_USE_BUTTONMATRIX` and `LV_USE_FLEX`. The keyboard's special keys are symbols that LVGL's own fonts have.
3. Mbed TLS needs `MBEDTLS_BIGNUM_C`, `MBEDTLS_SHA512_C`, `MBEDTLS_MD_C` and `MBEDTLS_CHACHAPOLY_C` besides what HTTPS needs.
4. Open it from the menu: `bz_open(parent, &(bz_config){ .body = ..., .bold = ..., .head = ..., .small = ..., .dir = "/store", .closed = back_to_menu });`

`dir` gets `.tidepool-tv` (pinned pages) and `.tidepool-tv-pairings` (keys for the TVs, readable by root only).

## Tests
`tests/build-pc.sh` builds for a PC with the sanitizers. Then `test_core unit` and `tests/run.sh OUT PYTHON`, which uses a small web site and pretended TVs made from pyatv's server code. `test_ui` runs the screens in memory and takes pictures of them.
