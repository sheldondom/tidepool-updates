#!/bin/bash
# Builds the web engine (NetSurf 3.11 with Tidepool's front end in tide/) for the iPod.
#   build.sh TARBALLS WORK CROSS-PREFIX      TARBALLS: a folder with the files named in SOURCES. Result: WORK/tidepool-web
# Needs bison, flex, gperf, xxd, cmake, pkg-config, libpng-dev and Perl's HTML::Parser on the PC.
set -euo pipefail
HERE=$(dirname "$(readlink -f "$0")"); DL=$(realpath "$1"); mkdir -p "$2"; B=$(realpath "$2"); X=$(realpath "$(dirname "$3")")/$(basename "$3"); J=${J:-$(nproc)}
"$HERE/deps.sh" "$DL" "$B" "$X"
S=$B/shim; mkdir -p $S; for t in gcc ar ranlib strip ld; do printf '#!/bin/sh\nexec %s%s "$@"\n' "$X" $t > $S/arm-tide-$t; done
printf '#!/bin/sh\nPKG_CONFIG_LIBDIR=%s/inst/lib/pkgconfig exec /usr/bin/pkg-config --static "$@"\n' "$B" > $S/pkg-config; chmod +x $S/*; export PATH=$S:$PATH
OPT="-O2 -marm -mcpu=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=hard -ffunction-sections -fdata-sections -fcommon"
N=$B/ns; IN=$N/inst; export CFLAGS="$OPT -I$B/inst/include" LDFLAGS="-L$B/inst/lib" PKG_CONFIG_PATH=$IN/lib/pkgconfig
one() { f=$1; grep -qF -- "$2" $f || { echo "$f has changed: $2" >&2; exit 1; }; python3 -I - "$f" "$2" "$3" <<'P'
import sys
p,a,b=sys.argv[1:]; s=open(p).read(); assert s.count(a)==1,(p,a,s.count(a)); open(p,"w").write(s.replace(a,b))
P
}
if [ ! -f $B/ns.ok ]; then
	rm -rf $N; mkdir $N; tar xzf $DL/netsurf_3.11.orig.tar.gz -C $N --strip-components=1; cd $N
	sed -i 's:-Werror::' libsvgtiny/Makefile; sed -i 's:/bin/which:which:' buildsystem/makefiles/Makefile.tools
	# NetSurf's own files: what is changed in them
	one netsurf/frontends/Makefile.hts "monkey riscos windows" "monkey riscos windows tide"
	one netsurf/frontends/framebuffer/font_freetype.c "FT_New_Face(library, fb_face->fontfile, fb_face->index, face)" "tide_face(library, fb_face->fontfile, fb_face->index, face)"
	one netsurf/frontends/framebuffer/font_freetype.c "		filepath_sfind(respaths, buf, fontname);" "		snprintf(buf, sizeof(buf), \"%s\", fontname);"
	one netsurf/frontends/framebuffer/font_freetype.c "/* cache manager faceID data" "int tide_face(FT_Library l, const char *name, long index, FT_Face *f);   /* the letters are in the program */
/* cache manager faceID data"
	one netsurf/frontends/framebuffer/font_freetype.c "        fb_faceid_t *fb_face; 

        fb_fill_scalar(fstyle, &srec);" "        fb_faceid_t *fb_face;

        if (ucs4 == 0x25e6 || ucs4 == 0x25cb || ucs4 == 0x25aa || ucs4 == 0x25a0) ucs4 = 0x2022;    /* Tidepool: bullets its letters do not have */
        fb_fill_scalar(fstyle, &srec);"
	one netsurf/content/fetch.c "	ret = fetch_file_register();" "	ret = NSERROR_OK;  /* Tidepool: a page has no way to the iPod's files */"
	one netsurf/utils/useragent.c '"X11; Linux"' '"Linux; Android 10; Mobile"'     # sites then send their phone pages
	one netsurf/content/fetchers/curl.c "	if (nsoption_charp(ca_bundle) &&" "	{	/* Tidepool: the list of certificates is in the program */
		size_t tide_n;
		const char *tide_p = tide_roots(&tide_n);
		struct curl_blob tide_b = { (void *)tide_p, tide_n, CURL_BLOB_NOCOPY };
		SETOPT(CURLOPT_CAINFO_BLOB, &tide_b);
	}
	if (nsoption_charp(ca_bundle) &&"
	one netsurf/content/fetchers/curl.c "#define UPDATES_PER_SECOND 2" "#define UPDATES_PER_SECOND 2
const char *tide_roots(size_t *n);"
	one netsurf/content/fetchers/curl.c "	SSL_CTX_set_options(sslctx, options);" "	SSL_CTX_set_options(sslctx, options);
	if (time(NULL) < 1798761600)    /* Tidepool: the iPod's clock is not set, so no certificate's dates can be checked */
		X509_VERIFY_PARAM_set_flags(SSL_CTX_get0_param(sslctx), X509_V_FLAG_NO_CHECK_TIME);"
	# a picture wider than the screen is made smaller
	L=netsurf/content/handlers/html/layout.c
	one $L "			*height = intrinsic_height;
	}
}" "			*height = intrinsic_height;
	}
	tide_fit(width, height);
}"
	one $L "static void
layout_get_object_dimensions(struct box *box," "int tide_width(void);
static void tide_fit(int *width, int *height)
{
	int most = tide_width() - 16;
	if (*width != AUTO && *height != AUTO && most > 0 && *width > most) { *height = (long long)*height * most / *width; *width = most; }
}
static void
layout_get_object_dimensions(struct box *box,"
	one $L "			if (b->object) {
				int temp_height = height;" "			if (b->flags & REPLACE_DIM)
				tide_fit(&width, &height);
			if (b->object) {
				int temp_height = height;"
	one $L "		/* block-level replaced element, see 10.3.4 and 10.6.2 */
		layout_get_object_dimensions(box, &width, &height,
				min_width, max_width, min_height, max_height);
	}" "		/* block-level replaced element, see 10.3.4 and 10.6.2 */
		layout_get_object_dimensions(box, &width, &height,
				min_width, max_width, min_height, max_height);
	}
	if (box->flags & REPLACE_DIM)
		tide_fit(&width, &height);"
	one $L "		padding[BOTTOM] += scrollbar_width_x;
	}

	if (box->object && !(box->flags & REPLACE_DIM) &&" "		padding[BOTTOM] += scrollbar_width_x;
	}
	if (box->flags & REPLACE_DIM)
		tide_fit(&width, &height);

	if (box->object && !(box->flags & REPLACE_DIM) &&"
	one $L "		if (b->object && !(b->flags & REPLACE_DIM)) {
			layout_get_object_dimensions(b, &b->width, &b->height," "		if (b->flags & REPLACE_DIM)
			tide_fit(&b->width, &b->height);
		if (b->object && !(b->flags & REPLACE_DIM)) {
			layout_get_object_dimensions(b, &b->width, &b->height,"
	for l in buildsystem libwapcaplet libparserutils libcss libhubbub libdom libnsbmp libnsgif libnsutils libutf8proc libnspsl libnslog libsvgtiny libnsfb nsgenbind; do
		if [ $l = nsgenbind ]; then CFLAGS=-O2 LDFLAGS= make -s -C $l install PREFIX=$IN HOST=$(gcc -dumpmachine) CC=gcc WARNFLAGS= NSSHARED=$IN/share/netsurf-buildsystem Q=@
		else make -s -j$J -C $l install PREFIX=$IN HOST=arm-tide DESTDIR= WARNFLAGS= NSSHARED=$IN/share/netsurf-buildsystem COMPONENT_TYPE=lib-static Q=@ LIBDIR=lib INCLUDEDIR=include NSFB_WLD_AVAILABLE=no NSFB_XCB_AVAILABLE=no NSFB_SDL_AVAILABLE=no NSFB_VNC_AVAILABLE=no; fi > $B/$l.log 2>&1 || { tail -20 $B/$l.log; echo "$l did not build"; exit 1; }
	done
	touch $B/ns.ok
fi
export PATH=$IN/bin:$PATH; cd $N/netsurf; F=frontends/tide; mkdir -p $F/res; for f in $HERE/tide/*; do cmp -s $f $F/${f##*/} || cp $f $F/; done
perl tools/split-messages.pl -l en -p fb -f messages -o $B/Messages -z resources/FatMessages 2>/dev/null || perl tools/split-messages.pl -l en -p fb -f messages resources/FatMessages > $B/Messages
mkdir -p $B/data; cp $HERE/../ui/fonts/*.ttf $HERE/../ui/tv-roots.pem $B/Messages resources/{default,internal,quirks}.css $B/data/; cp -u resources/{default,internal,quirks}.css $F/res/; ln -sfn ../../framebuffer/res/Messages $F/res/Messages 2>/dev/null || true
OB=build/$(uname -s)-tide; mkdir -p $OB; ${X}gcc -c -I$B/data -Wa,-I$B/data -o $B/data.o $HERE/tide/data.S
make -j$J TARGET=tide PREFIX=/usr CC=arm-tide-gcc BUILD_CC=gcc HOST=Linux SHELL=/bin/bash PKG_CONFIG=pkg-config TIDE_CFLAGS="$CFLAGS" TIDE_LDFLAGS="$LDFLAGS $B/data.o" > $B/netsurf.log 2>&1 || { grep -E "error|undefined|Error" $B/netsurf.log | head -40; exit 1; }
${X}strip -o $B/tidepool-web tidepool-web; ls -l $B/tidepool-web
