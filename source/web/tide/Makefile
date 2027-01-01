# SPDX-License-Identifier: GPL-2.0-only
# NetSurf for Tidepool: pages are drawn by the framebuffer front end's plotters into memory shared with Tidepool.
CFLAGS += -std=gnu99 -Dnsframebuffer -Dsmall -DFB_USE_FREETYPE -D_GNU_SOURCE
CFLAGS += '-DNETSURF_FB_RESPATH=""' '-DNETSURF_FB_FONTPATH=""'
CFLAGS += '-DNETSURF_FB_FONT_SANS_SERIF="regular"' '-DNETSURF_FB_FONT_SANS_SERIF_BOLD="bold"' '-DNETSURF_FB_FONT_SANS_SERIF_ITALIC="regular"' '-DNETSURF_FB_FONT_SANS_SERIF_ITALIC_BOLD="bold"'
CFLAGS += '-DNETSURF_FB_FONT_SERIF="regular"' '-DNETSURF_FB_FONT_SERIF_BOLD="bold"' '-DNETSURF_FB_FONT_MONOSPACE="mono"' '-DNETSURF_FB_FONT_MONOSPACE_BOLD="mono"' '-DNETSURF_FB_FONT_CURSIVE="regular"' '-DNETSURF_FB_FONT_FANTASY="regular"'
NETSURF_USE_FREETYPE2 := YES
$(eval $(call pkg_config_find_and_add,freetype2,freetype2))
LDFLAGS += -Wl,--whole-archive
$(eval $(call pkg_config_find_and_add,libnsfb,libnsfb))
LDFLAGS += -Wl,--no-whole-archive -static -Wl,--gc-sections $(TIDE_LDFLAGS) -lpthread -latomic -lm
MESSAGES_FILTER=fb
MESSAGES_TARGET=$(FRONTEND_RESOURCES_DIR)
S_FRONTEND := main.c $(addprefix ../framebuffer/,framebuffer.c schedule.c bitmap.c clipboard.c font_freetype.c findfile.c)
SOURCES = $(S_COMMON) $(S_IMAGE) $(S_BROWSER) $(S_FRONTEND)
EXETARGET := tidepool-web
install-tide:
package-tide:
