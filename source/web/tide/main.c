/* SPDX-License-Identifier: GPL-2.0-only */
/* NetSurf 3.11's engine for Tidepool: one page, drawn in tiles that Tidepool shows. See tide.h for how the two talk.
   It runs without rights, and cannot write to any file: cookies, pictures and pages are in its memory and go when it ends. */
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <libnsfb.h>
#include <libnsfb_plot.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include "utils/utils.h"
#include "utils/nsoption.h"
#include "utils/messages.h"
#include "utils/nsurl.h"
#include "utils/log.h"
#include "content/content_protected.h"
#include "content/hlcache.h"
#include "content/fetch.h"
#include "netsurf/bitmap.h"
#include "netsurf/browser_window.h"
#include "netsurf/content.h"
#include "netsurf/window.h"
#include "netsurf/misc.h"
#include "netsurf/form.h"
#include "netsurf/fetch.h"
#include "netsurf/download.h"
#include "netsurf/keypress.h"
#include "netsurf/mouse.h"
#include "netsurf/plotters.h"
#include "netsurf/netsurf.h"
#include "desktop/browser_private.h"
#include "desktop/browser_history.h"
#include "desktop/download.h"
#include "desktop/textarea.h"
#include "html/private.h"
#include "html/box.h"
#include "html/form_internal.h"
struct fbtk_bitmap;
#include "framebuffer/framebuffer.h"
#include "framebuffer/schedule.h"
#include "framebuffer/font.h"
#include "framebuffer/clipboard.h"
#include "framebuffer/bitmap.h"
#include "tide/tide.h"

#define SOCK 3
#define SHM 4
extern const char d_regular[], d_regular_end[], d_bold[], d_bold_end[], d_mono[], d_mono_end[], d_roots[], d_roots_end[], d_messages[], d_messages_end[],
	d_default_css[], d_default_css_end[], d_internal_css[], d_internal_css_end[], d_quirks_css[], d_quirks_css_end[];

int tide_face(FT_Library l, const char *name, long index, FT_Face *f);
const char *tide_roots(size_t *n);
int tide_width(void);

struct gui_window { struct browser_window *bw; };
static struct gui_window *win;
static struct tide_shm *shm;
static bool dirty[TIDE_TILES], drawn, caret, closing, moved;      /* moved: this page was scrolled by hand */
static int W = 320, H = 390, X, Y;
static nsfb_t *tile;
static uint8_t *tile_pix; static int tile_line;
static struct form_control *menu;

static void say(const char *f, ...)
{
	char b[9000];
	va_list v;
	va_start(v, f);
	int n = vsnprintf(b, sizeof(b) - 1, f, v);
	va_end(v);
	if (n < 0) return;
	if (n > (int)sizeof(b) - 2) n = sizeof(b) - 2;
	for (int i = 0; i < n; i++) if ((unsigned char)b[i] < ' ') b[i] = ' ';
	b[n++] = '\n';
	for (int at = 0; at < n; ) {
		ssize_t g = send(SOCK, b + at, n - at, MSG_NOSIGNAL);
		if (g < 0 && errno == EINTR) continue;
		if (g <= 0) _exit(0);           /* Tidepool is gone */
		at += g;
	}
}

/* ---- called from NetSurf's own files (see ../build.sh) ---- */
int tide_face(FT_Library l, const char *name, long index, FT_Face *f)
{
	const char *a = d_regular, *e = d_regular_end;
	if (!strcmp(name, "bold")) { a = d_bold; e = d_bold_end; }
	if (!strcmp(name, "mono")) { a = d_mono; e = d_mono_end; }
	return FT_New_Memory_Face(l, (const FT_Byte *)a, e - a, index, f);
}
int tide_width(void) { return W; }
const char *tide_roots(size_t *n) { *n = d_roots_end - d_roots; return d_roots; }

/* ---- the field that is being typed in ---- */
static struct form_control *field_in(struct browser_window *bw)
{
	struct hlcache_handle *h = bw->current_content;
	if (h && content_get_type(h) == CONTENT_HTML) {
		html_content *c = (html_content *)hlcache_handle_get_content(h);
		if (c->focus_type == HTML_FOCUS_TEXTAREA && c->focus_owner.textarea) return c->focus_owner.textarea->gadget;
	}
	if (bw->focus && bw->focus != bw) return field_in(bw->focus);
	return NULL;
}
static void say_field(void)
{
	struct form_control *f = field_in(win->bw);
	char v[4096] = "";
	int others = 0;
	if (!f) return;
	if (f->data.text.ta) textarea_get_text(f->data.text.ta, v, sizeof(v));
	if (f->form) for (struct form_control *o = f->form->controls; o; o = o->next) others += o != f && (o->type == GADGET_TEXTBOX || o->type == GADGET_PASSWORD || o->type == GADGET_TEXTAREA);
	say("field %s %d %s", f->type == GADGET_PASSWORD ? "password" : f->type == GADGET_TEXTAREA ? "area" : "text", f->form && !others && f->type != GADGET_TEXTAREA, v);
}
static void fill(const char *t)
{
	if (!field_in(win->bw)) return;
	browser_window_key_press(win->bw, NS_KEY_SELECT_ALL);
	browser_window_key_press(win->bw, NS_KEY_DELETE_LEFT);
	for (size_t i = 0, n = strlen(t); i < n; ) {
		unsigned char c = t[i++];
		int more = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
		uint32_t u = more ? c & (0x3f >> more) : c;
		while (more-- && i < n) u = u << 6 | (t[i++] & 0x3f);
		browser_window_key_press(win->bw, u);
	}
}

/* ---- the page as tiles ---- */
static void drop_tiles(void) { for (int i = 0; i < TIDE_TILES; i++) dirty[i] = true; }
static int tile_at(int col, int row) { for (int i = 0; i < TIDE_TILES; i++) if (shm->at[i].row == row && shm->at[i].col == col) return i; return -1; }
static void extent(int *w, int *h) { *w = *h = 0; if (win && win->bw) browser_window_get_extents(win->bw, true, w, h); }
static bool draw_one(void)              /* the most wanted tile that is missing or old; false: all is there */
{
	int pw, ph, r0 = Y / TIDE_H_, r1 = (Y + H - 1) / TIDE_H_, c0 = X / TIDE_W, c1 = (X + W - 1) / TIDE_W, best = 1 << 20, col = 0, row = 0;
	if (!win || !win->bw || !browser_window_redraw_ready(win->bw)) return false;
	extent(&pw, &ph);
	if (ph < H) ph = H;
	if (pw < W) pw = W;
	for (int r = r0 - 2; r <= r1 + 3; r++) for (int c = c0; c <= c1; c++) {
		if (r < 0 || r * TIDE_H_ >= ph || c * TIDE_W >= pw) continue;
		int far = r < r0 ? 2 * (r0 - r) + 1 : r > r1 ? 2 * (r - r1) : 0, i = tile_at(c, r);
		if ((i < 0 || dirty[i]) && far < best) { best = far; col = c; row = r; }
	}
	if (best == 1 << 20) return false;
	int i = tile_at(col, row);
	if (i < 0) {                            /* the one furthest away makes room */
		int worst = -1;
		for (int k = 0; k < TIDE_TILES; k++) {
			int d = shm->at[k].row < 0 ? 1 << 20 : abs(shm->at[k].row - (r0 + r1) / 2) + 8 * (shm->at[k].col < c0 || shm->at[k].col > c1);
			if (d > worst) { worst = d; i = k; }
		}
		shm->at[i].row = -1;
	}
	struct rect clip = { 0, 0, TIDE_W, TIDE_H_ };
	struct redraw_context ctx = { .interactive = true, .background_images = true, .plot = &fb_plotters };
	nsfb_bbox_t all = { 0, 0, TIDE_W, TIDE_H_ };
	dirty[i] = false;
	framebuffer_set_surface(tile);
	nsfb_plot_set_clip(tile, &all);
	nsfb_plot_rectangle_fill(tile, &all, 0xffffffff);
	browser_window_redraw(win->bw, -col * TIDE_W, -row * TIDE_H_, &clip, &ctx);
	for (int y = 0; y < TIDE_H_; y++) memcpy(shm->pix[i] + y * TIDE_W, tile_pix + y * tile_line, TIDE_W * 4);
	__sync_synchronize();
	shm->at[i].col = col; shm->at[i].row = row;
	drawn = true;
	return true;
}

/* ---- what NetSurf asks of a window ---- */
static struct gui_window *w_create(struct browser_window *bw, struct gui_window *old, gui_window_create_flags fl)
{
	(void)old; (void)fl;
	if (win) return NULL;                   /* one page at a time */
	win = calloc(1, sizeof(*win));
	if (win) win->bw = bw;
	return win;
}
static void w_destroy(struct gui_window *g) { if (g == win) win = NULL; free(g); menu = NULL; caret = false; }
static nserror w_invalidate(struct gui_window *g, const struct rect *r)
{
	(void)g;
	for (int i = 0; i < TIDE_TILES; i++) {
		int x = shm->at[i].col * TIDE_W, y = shm->at[i].row * TIDE_H_;
		if (!r || (r->x0 < x + TIDE_W && r->x1 > x && r->y0 < y + TIDE_H_ && r->y1 > y)) dirty[i] = true;
	}
	return NSERROR_OK;
}
static bool w_get_scroll(struct gui_window *g, int *x, int *y) { (void)g; *x = X; *y = Y; return true; }
static nserror w_set_scroll(struct gui_window *g, const struct rect *r) { (void)g; if (moved && !r->x0 && !r->y0) return NSERROR_OK; X = r->x0 < 0 ? 0 : r->x0; Y = r->y0 < 0 ? 0 : r->y0; say("scroll %d %d", X, Y); return NSERROR_OK; }
static nserror w_dimensions(struct gui_window *g, int *w, int *h) { (void)g; *w = W; *h = H; return NSERROR_OK; }
static void say_extent(void) { int w, h; extent(&w, &h); say("extent %d %d", w, h); }
static void page_done(void)
{
	size_t n = 0;
	struct hlcache_handle *h = win->bw->current_content;
	browser_window_page_info_state s = browser_window_get_page_info_state(win->bw);
	say("safe %d", s == PAGE_STATE_SECURE_OVERRIDE);
	say("back %d", win->bw->internal_nav ? win->bw->current_parameters.url != NULL : browser_window_history_back_available(win->bw));
	say_extent();
	const uint8_t *p = h && content_get_type(h) == CONTENT_HTML ? content_get_source_data(h, &n) : NULL;
	if (p && n && n <= TIDE_SOURCE && (memmem(p, n, "<video", 6) || memmem(p, n, "og:video", 8) || memmem(p, n, ".m3u8", 5) || memmem(p, n, ".mp4", 4))) { memcpy(shm->source, p, n); say("source %zu", n); }
}
static nserror w_event(struct gui_window *g, enum gui_window_event e)
{
	(void)g;
	switch (e) {
	case GW_EVENT_UPDATE_EXTENT: say_extent(); break;
	case GW_EVENT_NEW_CONTENT: menu = NULL; if (caret) say("nofield"); caret = moved = false; drop_tiles(); say("new"); break;
	case GW_EVENT_START_THROBBER: say("busy 1"); break;
	case GW_EVENT_STOP_THROBBER: if (!closing && win && win->bw) page_done(); say("busy 0"); break;
	case GW_EVENT_REMOVE_CARET: if (caret) say("nofield"); caret = false; break;
	case GW_EVENT_SCROLL_START: X = Y = 0; say("scroll 0 0"); break;
	default: break;
	}
	return NSERROR_OK;
}
static void w_title(struct gui_window *g, const char *t) { (void)g; if (t && !strcmp(t, "End of the engine") && getenv("TIDE_TEST")) abort(); say("title %s", t ? t : ""); }
static nserror w_url(struct gui_window *g, struct nsurl *u) { (void)g; say("url %s", nsurl_access(u)); return NSERROR_OK; }
static void w_caret(struct gui_window *g, int x, int y, int h, const struct rect *c) { (void)g; (void)x; (void)y; (void)h; (void)c; caret = true; }
static void w_select(struct gui_window *g, struct form_control *f)
{
	(void)g;
	menu = f;
	say("select %s", f->data.select.multiple ? "several" : "one");
	for (struct form_option *o = f->data.select.items; o; o = o->next) say("option %d %s", o->selected, o->text);
	say("choose");
}
static struct gui_window_table window_table = {
	.create = w_create, .destroy = w_destroy, .invalidate = w_invalidate, .get_scroll = w_get_scroll, .set_scroll = w_set_scroll, .get_dimensions = w_dimensions,
	.event = w_event, .set_title = w_title, .set_url = w_url, .place_caret = w_caret, .create_form_select_menu = w_select,
};
static struct gui_misc_table misc_table = { .schedule = framebuffer_schedule };

/* ---- NetSurf's own files are in the program ---- */
static const char *filetype(const char *p) { const char *d = strrchr(p, '.'); return d && !strcmp(d, ".css") ? "text/css" : "text/html"; }
static nsurl *resource_url(const char *p) { (void)p; return NULL; }
static nserror resource_data(const char *p, const uint8_t **d, size_t *n)
{
	static const struct { const char *name, *a, *e; } r[] = { { "default.css", d_default_css, d_default_css_end }, { "internal.css", d_internal_css, d_internal_css_end }, { "quirks.css", d_quirks_css, d_quirks_css_end } };
	for (unsigned i = 0; i < 3; i++) if (!strcmp(p, r[i].name)) { *d = (const uint8_t *)r[i].a; *n = r[i].e - r[i].a; return NSERROR_OK; }
	return NSERROR_NOT_FOUND;
}
static nserror resource_done(const uint8_t *d) { (void)d; return NSERROR_OK; }
static struct gui_fetch_table fetch_table = { .filetype = filetype, .get_resource_url = resource_url, .get_resource_data = resource_data, .release_resource_data = resource_done };

/* ---- a file instead of a page: a video is for the TV, the rest is not kept ---- */
struct gui_download_window { int x; };
static struct gui_download_window *d_create(download_context *c, struct gui_window *g)
{
	const char *t = download_context_get_mime_type(c);
	(void)g;
	if (t && (!strncasecmp(t, "video/", 6) || strcasestr(t, "mpegurl"))) say("video %s", nsurl_access(download_context_get_url(c)));
	else say("cannot %s", t ? t : "");
	return NULL;
}
static nserror d_data(struct gui_download_window *d, const char *p, unsigned n) { (void)d; (void)p; (void)n; return NSERROR_OK; }
static void d_error(struct gui_download_window *d, const char *m) { (void)d; (void)m; }
static void d_done(struct gui_download_window *d) { (void)d; }
static struct gui_download_table download_table = { .create = d_create, .data = d_data, .error = d_error, .done = d_done };

/* ---- what Tidepool asks for ---- */
static void go(const char *t, bool fresh)
{
	nsurl *u;
	if (strncasecmp(t, "http://", 7) && strncasecmp(t, "https://", 8)) return;
	if (nsurl_create(t, &u) != NSERROR_OK) { say("title This address cannot be opened"); say("busy 0"); return; }
	X = Y = 0;
	if (fresh && win) { closing = true; browser_window_destroy(win->bw); closing = false; for (int i = 0; i < TIDE_TILES; i++) shm->at[i].row = -1; }
	nserror e;
	struct browser_window *bw;
	if (win) e = browser_window_navigate(win->bw, u, NULL, BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
	else e = browser_window_create(BW_CREATE_HISTORY, u, NULL, NULL, &bw);
	nsurl_unref(u);
	if (e != NSERROR_OK) { say("title %s", messages_get_errorcode(e)); say("busy 0"); }
}
static void tap(int x, int y)
{
	static const signed char near[][2] = { { 0, 0 }, { 0, -6 }, { 0, 6 }, { -6, 0 }, { 6, 0 }, { 0, -12 }, { 0, 12 }, { -12, 0 }, { 12, 0 } };
	struct browser_window_features f;
	struct browser_window *bw = win->bw;
	bool typing = false;
	for (unsigned i = 0; i < 9; i++)        /* a finger is wider than a link */
		if (browser_window_get_features(bw, x + near[i][0], y + near[i][1], &f) == NSERROR_OK && (f.link || f.form_features != CTX_FORM_NONE)) { x += near[i][0]; y += near[i][1]; typing = f.form_features == CTX_FORM_TEXT; break; }
	browser_window_mouse_track(bw, BROWSER_MOUSE_HOVER, x, y);
	browser_window_mouse_click(bw, BROWSER_MOUSE_PRESS_1, x, y);
	browser_window_mouse_click(bw, BROWSER_MOUSE_CLICK_1, x, y);
	if (win && win->bw) browser_window_mouse_track(win->bw, BROWSER_MOUSE_HOVER, x, y);
	if (win && win->bw && caret && typing) say_field();
}
static void order(char *l)
{
	int a, b;
	if (!strncmp(l, "open ", 5)) go(l + 5, true);
	else if (!strncmp(l, "go ", 3)) go(l + 3, false);
	else if (sscanf(l, "scripts %d", &a) == 1) nsoption_set_bool(enable_javascript, a);
	else if (sscanf(l, "size %d %d", &a, &b) == 2 && a > 0 && a <= 2000 && b > 0 && b <= 2000) {
		int was = W;
		W = a; H = b;
		if (win && was != W) browser_window_schedule_reformat(win->bw);
	}
	else if (sscanf(l, "view %d %d", &a, &b) == 2) { X = a < 0 ? 0 : a; Y = b < 0 ? 0 : b; moved = true; }
	else if (!strcmp(l, "memory") && getenv("TIDE_TEST")) {
		FILE *f = fopen("/proc/self/maps", "r");
		unsigned long x, y, all = 0;
		char b[300];
		while (f && fgets(b, sizeof(b), f)) if (sscanf(b, "%lx-%lx", &x, &y) == 2) all += y - x;
		if (f) fclose(f);
		say("memory %lu KB", all >> 10);
	}
	else if (!win || !win->bw) return;
	else if (sscanf(l, "tap %d %d", &a, &b) == 2) tap(a, b);
	else if (!strncmp(l, "text ", 5)) fill(l + 5);
	else if (!strcmp(l, "enter")) { if (field_in(win->bw)) browser_window_key_press(win->bw, NS_KEY_CR); }
	else if (sscanf(l, "pick %d", &a) == 1) { if (menu && a >= 0 && a < menu->data.select.num_items) form_select_process_selection(menu, a); }
	else if (!strcmp(l, "back")) browser_window_history_back(win->bw, false);
	else if (!strcmp(l, "reload")) browser_window_reload(win->bw, true);
	else if (!strcmp(l, "stop")) browser_window_stop(win->bw);
}
static void orders(void)
{
	static char b[16384];
	static size_t n;
	ssize_t g;
	while ((g = recv(SOCK, b + n, sizeof(b) - 1 - n, MSG_DONTWAIT)) > 0) {
		char *s = b, *e;
		n += g; b[n] = 0;
		while ((e = memchr(s, '\n', b + n - s))) { *e = 0; order(s); s = e + 1; }
		n = b + n - s;
		memmove(b, s, n);
		if (n == sizeof(b) - 1) n = 0;
	}
	if (!g) _exit(0);
}
static void limits(void)
{
	struct rlimit none = { 0, 0 }, mem = { 104 << 20, 104 << 20 };
	setrlimit(RLIMIT_CORE, &none);
	if (!getenv("TIDE_TEST")) setrlimit(RLIMIT_AS, &mem);   /* a page that wants more ends here, and not Tidepool */
	signal(SIGPIPE, SIG_IGN); signal(SIGXFSZ, SIG_IGN);
	prctl(PR_SET_PDEATHSIG, SIGKILL);
	if (geteuid() == 0) {
		int f = open("/proc/self/oom_score_adj", O_WRONLY);
		if (f >= 0) { if (write(f, "1000", 4) != 4) { } close(f); }
		if (setgroups(0, NULL) || setresgid(65534, 65534, 65534) || setresuid(65534, 65534, 65534)) _exit(3);
		prctl(PR_SET_PDEATHSIG, SIGKILL);       /* changing who one is clears it */
	}
	prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
	setrlimit(RLIMIT_FSIZE, &none);         /* no file can be written, by anything in here */
}
static nserror defaults(struct nsoption_s *d)
{
	(void)d;
	nsoption_set_bool(enable_javascript, false);
	nsoption_set_bool(core_select_menu, false);
	nsoption_set_bool(target_blank, false);
	nsoption_set_bool(do_not_track, true);
	nsoption_set_uint(min_reflow_period, 250);
	nsoption_set_int(memory_cache_size, 6 << 20);
	nsoption_set_uint(disc_cache_size, 0);
	nsoption_set_int(max_fetchers, 8);
	nsoption_set_int(max_fetchers_per_host, 4);
	return NSERROR_OK;
}
static bool no_log(FILE *f) { (void)f; return true; }
int main(int argc, char **argv)
{
	struct netsurf_table t = { .misc = &misc_table, .window = &window_table, .clipboard = framebuffer_clipboard_table, .fetch = &fetch_table,
		.utf8 = framebuffer_utf8_table, .bitmap = framebuffer_bitmap_table, .layout = framebuffer_layout_table, .download = &download_table };
	shm = mmap(NULL, sizeof(*shm), PROT_READ | PROT_WRITE, MAP_SHARED, SHM, 0);
	if (shm == MAP_FAILED) return 2;
	close(SHM);
	limits();
	for (int i = 0; i < TIDE_TILES; i++) shm->at[i].row = -1;
	if (netsurf_register(&t) != NSERROR_OK) return 4;
	nslog_init(no_log, &argc, argv);
	if (nsoption_init(defaults, &nsoptions, &nsoptions_default) != NSERROR_OK) return 5;
	messages_add_from_inline((const uint8_t *)d_messages, d_messages_end - d_messages);
	if (netsurf_init(NULL) != NSERROR_OK) return 6;
	if (!fb_font_init()) return 7;
	tile = nsfb_new(NSFB_SURFACE_RAM);
	if (!tile || nsfb_set_geometry(tile, TIDE_W, TIDE_H_, NSFB_FMT_XRGB8888) || nsfb_init(tile) || nsfb_get_buffer(tile, &tile_pix, &tile_line)) return 8;
	say("ready");
	for (;;) {
		fd_set r, w, e;
		int max = -1, n = 1, wait = schedule_run();
		struct pollfd p[65] = { { .fd = SOCK, .events = POLLIN } };
		orders();
		bool more = draw_one();
		if (drawn && !more) { say("draw"); drawn = false; }
		else if (drawn) { static int k; if (++k % 2 == 0) { say("draw"); drawn = false; } }
		if (fetch_fdset(&r, &w, &e, &max) == NSERROR_OK && max >= 0) {
			wait = schedule_run();
			for (int f = 0; f <= max && n < 65; f++) {
				short ev = (FD_ISSET(f, &r) ? POLLIN : 0) | (FD_ISSET(f, &w) ? POLLOUT : 0);
				if (ev) p[n++] = (struct pollfd){ .fd = f, .events = ev };
			}
		}
		poll(p, n, more ? 0 : wait);
	}
}
