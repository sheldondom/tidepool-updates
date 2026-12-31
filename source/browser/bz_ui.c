/* What is on the screen: the TV-like home page with its tiles, a web page, and the TV panel.
   Downloads run on one thread of their own, which never touches LVGL; a timer collects what it has done. */
#define _GNU_SOURCE
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "lvgl.h"
#include "bz.h"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS 8192
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "stb_image.h"
#pragma GCC diagnostic pop

#define PAGE_MAX (3u << 20)
#define PIC_MAX (3u << 20)
#define PIC_PIXELS (5 << 20)            /* a picture is unpacked whole before it is made small: 15 MB */
#define PICS_KEPT (6 << 20)             /* bytes of small pictures of one page */
#define HISTORY 30
#define PINS 24

#define C_BG lv_color_hex(0x0b0f1a)
#define C_BAR lv_color_hex(0x151b2b)
#define C_CARD lv_color_hex(0x202940)
#define C_TEXT lv_color_hex(0xe8ecf5)
#define C_DIM lv_color_hex(0x93a0bb)
#define C_LINK lv_color_hex(0x7ab8ff)
#define C_GO lv_color_hex(0x2f7cf6)

/* ---- the downloading thread ---- */
enum { J_NONE, J_PAGE, J_PIC, J_FIND };
typedef struct { int kind, ref, max_w; unsigned gen; char *url; } job;
typedef struct { int kind, ref, w, h, ntv; unsigned gen; bz_page *page; uint16_t *pix; bz_tv tv[8]; } done;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static job todo, finding;
static done ready[2];                   /* one of the network's work, one of looking for TVs */
static int has[2], busy[2], threads;
static volatile unsigned gen;           /* what was asked for before this number is not wanted any more */

static int stale(void *a) { return ((job *)a)->gen != gen; }
static void drop(done *d) { bz_page_free(d->page); free(d->pix); memset(d, 0, sizeof(*d)); }
static void fetch_page(job *j, done *d)
{
	bz_reply r;
	char *url = strdup(j->url);
	for (int i = 0; url && i < 5; i++) {
		if (bz_is_video(url)) { d->page = bz_video_page(url); break; }
		if (bz_get(url, PAGE_MAX, stale, j, &r)) { d->page = bz_message(url, "This page did not open", r.err); bz_reply_free(&r); break; }
		if (!strncasecmp(r.type, "video/", 6) || strcasestr(r.type, "mpegurl")) d->page = bz_video_page(r.url);
		else if (r.type[0] && strncasecmp(r.type, "text/", 5) && !strcasestr(r.type, "html") && !strcasestr(r.type, "xml") && !strcasestr(r.type, "json"))
			d->page = bz_message(r.url, "This cannot be shown", r.type);
		else d->page = bz_parse(r.body, r.len, strcasestr(r.type, "json") ? "text/plain" : r.type, r.url);
		if (d->page && !d->page->nitem && !d->page->refresh) {
			bz_page_free(d->page);
			d->page = r.status >= 400 ? bz_message(r.url, "This page did not open", "The site says it is not there, or not for us.")
				: bz_message(r.url, "Nothing to show", "This page is made by scripts, which this browser does not run.");
		}
		bz_reply_free(&r);
		if (!d->page || !d->page->refresh || i == 4 || !strcmp(d->page->refresh, url)) break;
		free(url); url = strdup(d->page->refresh);
		bz_page_free(d->page); d->page = NULL;
	}
	free(url);
	if (!d->page) d->page = bz_message(j->url, "This page did not open", "There is not enough memory for it.");
}
static void fetch_pic(job *j, done *d)
{
	bz_reply r;
	int w, h, n;
	d->w = d->h = -1;
	if (bz_get(j->url, PIC_MAX, stale, j, &r)) { bz_reply_free(&r); return; }
	unsigned char *p = NULL;
	if (r.status == 200 && stbi_info_from_memory((unsigned char *)r.body, r.len, &w, &h, &n) && w > 0 && h > 0 && (long long)w * h <= PIC_PIXELS)
		p = stbi_load_from_memory((unsigned char *)r.body, r.len, &w, &h, &n, 4);
	bz_reply_free(&r);
	if (!p) return;
	int W = w > j->max_w ? j->max_w : w, H = (long long)h * W / w;
	if (H > 1200) { H = 1200; W = (long long)w * H / h; }
	if (H < 1) H = 1;
	if (W < 1) W = 1;
	if (W >= 16 && H >= 8 && (d->pix = malloc(W * H * 2))) {
		for (int y = 0; y < H; y++) {
			int y0 = (long long)y * h / H, y1 = (long long)(y + 1) * h / H; if (y1 <= y0) y1 = y0 + 1;
			for (int x = 0; x < W; x++) {
				int x0 = (long long)x * w / W, x1 = (long long)(x + 1) * w / W; if (x1 <= x0) x1 = x0 + 1;
				unsigned s[4] = { 0 }, k = (x1 - x0) * (y1 - y0);
				for (int v = y0; v < y1; v++) for (int u = x0; u < x1; u++) { unsigned char *c = p + 4 * ((size_t)v * w + u); s[0] += c[0]; s[1] += c[1]; s[2] += c[2]; s[3] += c[3]; }
				unsigned a = s[3] / k, c[3];
				for (int i = 0; i < 3; i++) c[i] = (s[i] / k * a + 0xf0 * (255 - a)) / 255;    /* see-through pictures are mostly drawn for light pages */
				d->pix[y * W + x] = (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3;
			}
		}
		d->w = W; d->h = H;
	}
	stbi_image_free(p);
}
static void *worker(void *v)
{
	int find = v != NULL;
	job *in = find ? &finding : &todo;
	for (;;) {
		job j; done d = { 0 };
		pthread_mutex_lock(&mu);
		busy[find] = 0;
		while (!in->kind || has[find]) pthread_cond_wait(&cv, &mu);
		j = *in; memset(in, 0, sizeof(*in)); busy[find] = 1;
		pthread_mutex_unlock(&mu);
		d.kind = j.kind; d.gen = j.gen; d.ref = j.ref;
		if (j.kind == J_PAGE) fetch_page(&j, &d);
		else if (j.kind == J_PIC) fetch_pic(&j, &d);
		else d.ntv = bz_air_find(d.tv, 8, 3000);
		free(j.url);
		pthread_mutex_lock(&mu); ready[find] = d; has[find] = 1; pthread_mutex_unlock(&mu);
	}
	return NULL;
}
static void ask_for(int kind, const char *url, int ref, int max_w)
{
	int find = kind == J_FIND;
	pthread_mutex_lock(&mu);
	while (threads < 2) {
		pthread_t t; pthread_attr_t a;
		pthread_attr_init(&a); pthread_attr_setstacksize(&a, 512 << 10); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
		int bad = pthread_create(&t, &a, worker, threads ? &finding : NULL);
		pthread_attr_destroy(&a);
		if (bad) break;
		threads++;
	}
	job *j = find ? &finding : &todo;
	free(j->url);
	*j = (job){ .kind = kind, .ref = ref, .max_w = max_w, .gen = gen, .url = url ? strdup(url) : NULL };
	if (url && !j->url) j->kind = J_NONE;
	pthread_cond_broadcast(&cv);
	pthread_mutex_unlock(&mu);
}

/* ---- the screen ---- */
typedef struct { int32_t x, y, w, h; int run, item; uint32_t off, len; } frag;  /* run < 0: the whole item */
typedef struct { lv_image_dsc_t d; int state; } pic;                            /* 0: not asked for, 1: asked, 2: here, 3: cannot be shown */
typedef struct { char *name, *url; } pinned;
static struct {
	bz_config c;
	lv_obj_t *root, *title, *body, *view, *back, *save, *bar, *status, *sheet, *kb;
	lv_timer_t *timer;
	bz_page *page;
	pic *pics; int npics; size_t kept;
	frag *f; int nf, cf;
	int32_t height;
	char *hist[HISTORY]; int32_t scroll[HISTORY]; int nhist, loading, going_back;
	pinned pin[PINS]; int npin;
	bz_tv tv[8]; int ntv, looking;
	char *cast;                                     /* the video that is waiting for a TV */
	int air_shown; int form;                        /* form: what the keyboard is for; -1: an address */
} U;
static const struct { const char *name, *url; uint32_t color; } tiles[] = {
	{ "Wikipedia", "https://en.wikipedia.org/wiki/Main_Page", 0x5b6785 },
	{ "News: NPR", "https://text.npr.org/", 0xb3402f },
	{ "News: CNN Lite", "https://lite.cnn.com/", 0xa81e2d },
	{ "Hacker News", "https://news.ycombinator.com/", 0xd9641e },
	{ "TV test video", "https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_fmp4/master.m3u8", 0x2a8c6a },
};
static const uint32_t pin_colors[] = { 0x3a5fb8, 0x7a45b0, 0x23808f, 0xa3487a, 0x8a6d1f, 0x3f7d3a };

static void show_home(void);
static void go(const char *url);
static void show_tvs(const char *url);
static void show_sheet_air(void);

static const lv_font_t *font_of(int style) { return style & BZ_HEAD ? U.c.head : style & BZ_BOLD ? U.c.bold : U.c.body; }
static lv_obj_t *box(lv_obj_t *p, lv_color_t c, int radius)
{
	lv_obj_t *o = lv_obj_create(p);
	lv_obj_remove_style_all(o);
	lv_obj_set_style_bg_color(o, c, 0); lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0); lv_obj_set_style_radius(o, radius, 0);
	return o;
}
static lv_obj_t *label(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c)
{
	lv_obj_t *l = lv_label_create(p);
	lv_label_set_text(l, t); lv_obj_set_style_text_font(l, f, 0); lv_obj_set_style_text_color(l, c, 0);
	return l;
}
static lv_obj_t *button(lv_obj_t *p, const char *t, lv_color_t c, lv_event_cb_t cb, void *data)
{
	lv_obj_t *b = box(p, c, 8);
	lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE); lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(b, lv_color_lighten(c, 60), LV_STATE_PRESSED);
	lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
	lv_obj_center(label(b, t, U.c.small, C_TEXT));
	return b;
}
static void set_title(const char *t) { lv_label_set_text(U.title, t && *t ? t : "Page"); }

/* ---- files ---- */
static int path_of(const char *n, char *o, size_t max) { return U.c.dir ? snprintf(o, max, "%s/%s", U.c.dir, n) < (int)max : 0; }
static void pins_load(void)
{
	char p[300], l[4096];
	FILE *f = path_of(".tidepool-tv", p, sizeof(p)) ? fopen(p, "r") : NULL;
	while (f && U.npin < PINS && fgets(l, sizeof(l), f)) {  /* address, space, name */
		l[strcspn(l, "\r\n")] = 0;
		char *s = strchr(l, ' ');
		if (!s) continue;
		*s++ = 0;
		char *u = bz_resolve(NULL, l);
		if (u) U.pin[U.npin++] = (pinned){ strdup(*s ? s : u), u };
	}
	if (f) fclose(f);
}
static void pins_save(void)
{
	char p[300], t[310];
	if (!path_of(".tidepool-tv", p, sizeof(p))) return;
	snprintf(t, sizeof(t), "%s.new", p);
	FILE *f = fopen(t, "w");
	if (!f) return;
	for (int i = 0; i < U.npin; i++) fprintf(f, "%s %s\n", U.pin[i].url, U.pin[i].name);
	int bad = fflush(f) || fsync(fileno(f));
	if (fclose(f) || bad) unlink(t); else rename(t, p);
}
static int pin_of(const char *url) { for (int i = 0; i < U.npin; i++) if (!strcmp(U.pin[i].url, url)) return i; return -1; }

/* ---- laying a page out ---- */
static frag *new_frag(void)
{
	if (U.nf == U.cf) { int c = U.cf ? U.cf * 2 : 512; frag *n = realloc(U.f, c * sizeof(*n)); if (!n) return NULL; U.f = n; U.cf = c; }
	return &U.f[U.nf++];
}
static uint32_t letter(const char *t, uint32_t *at, uint32_t end)      /* the text is good UTF-8: bz_html.c made it */
{
	unsigned char c = t[(*at)++];
	int n = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
	uint32_t v = n ? c & (0x3f >> n) : c;
	while (n-- && *at < end) v = v << 6 | (t[(*at)++] & 0x3f);
	return v;
}
static int32_t lay_text(const bz_page *p, int item, int32_t y, int32_t left, int32_t right)
{
	const bz_item *it = &p->item[item];
	int32_t x = left, high = 0;
	int first = U.nf;               /* the first piece of this line */
#define END_LINE() do { if (!high) high = lv_font_get_line_height(U.c.body); for (int q = first; q < U.nf; q++) { U.f[q].y = y + high - U.f[q].h; } y += high + 2; high = 0; x = left; first = U.nf; } while (0)
	for (uint32_t r = it->r0; r < it->r0 + it->nr; r++) {
		const bz_run *run = &p->run[r];
		const lv_font_t *fo = font_of(run->style);
		int32_t fh = lv_font_get_line_height(fo);
		uint32_t at = run->off, end = run->off + run->len;
		frag *cur = NULL;
		while (at < end) {
			uint32_t s = at, e, n;
			int32_t w = 0, sp = 0;
			if (p->text[at] == '\n') { at++; if (!high) high = fh; END_LINE(); cur = NULL; continue; }
			while (at < end && p->text[at] == ' ') { sp += lv_font_get_glyph_width(fo, ' ', 0); at++; }
			uint32_t ws = at;
			for (e = at; e < end && p->text[e] != ' ' && p->text[e] != '\n'; e = n) {       /* one word; wide scripts have none */
				n = e; uint32_t c = letter(p->text, &n, end), m = n, nx = n < end ? letter(p->text, &m, end) : 0;
				int32_t g = lv_font_get_glyph_width(fo, c, nx);
				if (e > at && (w + g > right - left || c >= 0x2e80)) break;
				w += g;
			}
			at = e;
			int glued = !sp && x > left && ws == run->off && e - ws <= 2 && ispunct((unsigned char)p->text[ws]);
			if (x > left && x + sp + w > right && !glued) { END_LINE(); cur = NULL; }
			if (x == left && first == U.nf && !(run->style & BZ_PRE)) { sp = 0; s = ws; }
			if (e == s) continue;
			if (!cur) { if (!(cur = new_frag())) return y; *cur = (frag){ .x = x, .h = fh, .run = r, .item = item, .off = s }; }
			cur->len = e - cur->off; cur->w += sp + w; x += sp + w;
			if (fh > high) high = fh;
		}
	}
	if (x > left || first < U.nf) END_LINE();
	return y;
}
static void layout(void)
{
	int32_t W = lv_obj_get_content_width(U.body), y = 8, m = 10;
	U.nf = 0;
	for (int i = 0; U.page && i < U.page->nitem; i++) {
		const bz_item *it = &U.page->item[i];
		int32_t left = m + it->indent * 12, h = 0, w = W - left - m;
		y += it->gap;
		if (it->type == BZ_TEXT) { y = lay_text(U.page, i, y, left, W - m); continue; }
		if (it->type == BZ_IMG) {
			pic *p = &U.pics[it->ref];
			if (p->state == 2) { h = p->d.header.h; w = p->d.header.w; }
			else if (p->state == 3) { if (it->nr && U.page->run[it->r0].link >= 0) y = lay_text(U.page, i, y, left, W - m); continue; }
			else if (it->w > 0 && it->h > 0) { int32_t want = it->w; if (want < w) w = want; h = (int64_t)it->h * w / want; if (h > 1200) h = 1200; }
			else h = 60;
		} else if (it->type == BZ_RULE) h = 1;
		else h = lv_font_get_line_height(U.c.bold) + 20;
		frag *f = new_frag();
		if (!f) break;
		*f = (frag){ left, y, w, h, -1, i, 0, 0 };
		y += h + (it->type == BZ_RULE ? 6 : 4);
	}
	U.height = y + 20;
	if (U.view) { lv_obj_set_height(U.view, U.height); lv_obj_invalidate(U.view); }
}
static int first_at(int32_t y)          /* the first piece that ends below y; they are in order, but for a few pixels in a line */
{
	int a = 0, b = U.nf;
	while (a < b) { int c = (a + b) / 2; if (U.f[c].y + U.f[c].h < y) a = c + 1; else b = c; }
	while (a > 0 && U.f[a - 1].y + U.f[a - 1].h + 60 > y) a--;
	return a;
}
static void text_at(lv_layer_t *l, const char *t, uint32_t n, const lv_font_t *f, lv_color_t c, const lv_area_t *a)
{
	char b[1024];
	lv_draw_label_dsc_t d;
	if (n > sizeof(b) - 1) n = sizeof(b) - 1;
	memcpy(b, t, n); b[n] = 0;
	lv_draw_label_dsc_init(&d);
	d.text = b; d.text_local = 1; d.font = f; d.color = c; d.flag = LV_TEXT_FLAG_EXPAND;
	lv_draw_label(l, &d, a);
}
static void rect_at(lv_layer_t *l, lv_color_t c, int radius, const lv_area_t *a)
{
	lv_draw_rect_dsc_t d;
	lv_draw_rect_dsc_init(&d);
	d.bg_color = c; d.radius = radius;
	lv_draw_rect(l, &d, a);
}
static void view_draw(lv_event_t *e)
{
	lv_layer_t *l = lv_event_get_layer(e);
	lv_area_t o;
	const bz_page *p = U.page;
	if (!p) return;
	lv_obj_get_coords(U.view, &o);
	int32_t top = l->_clip_area.y1 - o.y1, end = l->_clip_area.y2 - o.y1;
	for (int i = first_at(top); i < U.nf && U.f[i].y <= end + 60; i++) {
		const frag *f = &U.f[i];
		const bz_item *it = &p->item[f->item];
		lv_area_t a = { o.x1 + f->x, o.y1 + f->y, o.x1 + f->x + f->w - 1, o.y1 + f->y + f->h - 1 };
		if (f->y > end || f->y + f->h < top) continue;
		if (f->run >= 0) {
			const bz_run *r = &p->run[f->run];
			a.x2 += 4;
			text_at(l, p->text + f->off, f->len, font_of(r->style), r->link >= 0 ? C_LINK : C_TEXT, &a);
		} else if (it->type == BZ_RULE) rect_at(l, C_CARD, 0, &a);
		else if (it->type == BZ_IMG) {
			pic *q = &U.pics[it->ref];
			if (q->state == 2) { lv_draw_image_dsc_t d; lv_draw_image_dsc_init(&d); d.src = &q->d; lv_draw_image(l, &d, &a); }
			else rect_at(l, C_BAR, 6, &a);
		} else {
			lv_area_t t = { a.x1 + 12, a.y1 + 10, a.x2 - 8, a.y2 };
			rect_at(l, it->type == BZ_VIDEO ? C_GO : C_CARD, 8, &a);
			if (it->type == BZ_VIDEO) { char b[40]; int n = p->video.n > 1 ? snprintf(b, sizeof(b), "Play on TV: video %d", it->ref + 1) : snprintf(b, sizeof(b), "Play on TV"); text_at(l, b, n, U.c.bold, C_TEXT, &t); }
			else if (it->nr) text_at(l, p->text + p->run[it->r0].off, p->run[it->r0].len, U.c.body, C_DIM, &t);
		}
	}
}
/* pictures near the screen are fetched, one at a time */
static void next_pic(void)
{
	if (!U.page || U.loading || U.kept > PICS_KEPT) return;
	int32_t top = lv_obj_get_scroll_y(U.body), h = lv_obj_get_height(U.body);
	for (int i = first_at(top - h / 2); i < U.nf && U.f[i].y < top + 2 * h; i++) {
		const bz_item *it = &U.page->item[U.f[i].item];
		if (U.f[i].run >= 0 || it->type != BZ_IMG || U.pics[it->ref].state) continue;
		U.pics[it->ref].state = 1;
		ask_for(J_PIC, U.page->img.v[it->ref], it->ref, lv_obj_get_content_width(U.body) - 20);
		return;
	}
}
static void drop_page(void)
{
	for (int i = 0; i < U.npics; i++) if (U.pics[i].d.data) { lv_image_cache_drop(&U.pics[i].d); free((void *)U.pics[i].d.data); }
	free(U.pics); U.pics = NULL; U.npics = 0; U.kept = 0;
	bz_page_free(U.page); U.page = NULL; U.nf = 0;
}

/* ---- the keyboard ---- */
static void kb_close(void) { if (U.kb) lv_obj_delete_async(U.kb); U.kb = NULL; }
static void kb_done(lv_event_t *e)
{
	lv_obj_t *ta = lv_event_get_user_data(e);
	char *t = strdup(lv_textarea_get_text(ta)), *u = NULL;
	int form = U.form;
	kb_close();
	if (t && form >= 0 && U.page && form < U.page->nform) {
		bz_form *f = &U.page->form[form];
		char *n = bz_quote(f->name), *q = bz_quote(t);
		int base = strcspn(f->action, "?");
		if (n && q && asprintf(&u, "%.*s?%s%s=%s", base, f->action, f->hidden ? f->hidden : "", n, q) < 0) u = NULL;
		free(n); free(q);
	} else if (t && form == -1) u = bz_from_typed(t);
	free(t);
	if (u) go(u);
	free(u);
}
static void kb_cancel(lv_event_t *e) { (void)e; kb_close(); }
static void kb_open(int form, const char *hint, const char *text)
{
	kb_close();
	U.form = form;
	U.kb = box(U.root, C_BG, 0);
	lv_obj_set_size(U.kb, lv_pct(100), lv_pct(100)); lv_obj_add_flag(U.kb, LV_OBJ_FLAG_FLOATING);
	lv_obj_t *ta = lv_textarea_create(U.kb);
	lv_textarea_set_one_line(ta, true); lv_textarea_set_placeholder_text(ta, hint); lv_textarea_set_text(ta, text);
	lv_obj_set_style_text_font(ta, U.c.body, 0);
	lv_obj_set_width(ta, lv_pct(94)); lv_obj_align(ta, LV_ALIGN_TOP_MID, 0, 56);
	lv_obj_add_event_cb(ta, kb_done, LV_EVENT_READY, ta);
	lv_obj_t *c = button(U.kb, "Cancel", C_CARD, kb_cancel, NULL), *g = button(U.kb, "Go", C_GO, kb_done, ta);
	lv_obj_set_size(c, 80, 36); lv_obj_align(c, LV_ALIGN_TOP_LEFT, 8, 8);
	lv_obj_set_size(g, 80, 36); lv_obj_align(g, LV_ALIGN_TOP_RIGHT, -8, 8);
	lv_obj_t *k = lv_keyboard_create(U.kb);
	lv_keyboard_set_textarea(k, ta);
	lv_obj_add_event_cb(k, kb_cancel, LV_EVENT_CANCEL, NULL);
}
static void on_search(lv_event_t *e) { (void)e; kb_open(-1, "Search or type an address", ""); }

/* ---- pages ---- */
static void view_tap(lv_event_t *e)
{
	(void)e;
	lv_point_t q; lv_area_t o;
	lv_indev_t *in = lv_indev_active();
	if (!in || !U.page || U.loading) return;
	lv_indev_get_point(in, &q); lv_obj_get_coords(U.view, &o);
	int32_t x = q.x - o.x1, y = q.y - o.y1, best = 12;
	const frag *hit = NULL;
	for (int i = first_at(y - 40); i < U.nf && U.f[i].y < y + 100; i++) {   /* the nearest thing that does something, up to 12 pixels away */
		const frag *f = &U.f[i];
		const bz_item *it = &U.page->item[f->item];
		int32_t dx = x < f->x ? f->x - x : x > f->x + f->w ? x - f->x - f->w : 0, dy = y < f->y ? f->y - y : y > f->y + f->h ? y - f->y - f->h : 0, d = dx > dy ? dx : dy;
		int does = f->run >= 0 ? U.page->run[f->run].link >= 0 : it->type == BZ_VIDEO || it->type == BZ_INPUT || (it->type == BZ_IMG && it->nr && U.page->run[it->r0].link >= 0);
		if (does && d < best) { best = d; hit = f; }
	}
	if (!hit) return;
	const bz_item *it = &U.page->item[hit->item];
	if (hit->run < 0 && it->type == BZ_VIDEO) show_tvs(U.page->video.v[it->ref]);
	else if (hit->run < 0 && it->type == BZ_INPUT) kb_open(it->ref, "Search", "");
	else {
		char *u = strdup(U.page->link.v[U.page->run[hit->run >= 0 ? (uint32_t)hit->run : it->r0].link]);
		if (u && bz_is_video(u)) show_tvs(u); else if (u) go(u);
		free(u);
	}
}
static void buttons(void)
{
	int page = U.nhist > 0;
	if (page) lv_obj_remove_flag(U.bar, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(U.bar, LV_OBJ_FLAG_HIDDEN);
	if (page) lv_label_set_text(lv_obj_get_child(U.save, 0), pin_of(U.hist[U.nhist - 1]) >= 0 ? "Unpin" : "Pin");
}
static void load(void)          /* the address at the top of the history */
{
	gen++; U.loading = 1;
	set_title("Loading...");
	buttons();
	ask_for(J_PAGE, U.hist[U.nhist - 1], 0, 0);
}
static void go(const char *url)
{
	if (U.nhist && U.view) U.scroll[U.nhist - 1] = lv_obj_get_scroll_y(U.body);
	if (U.nhist == HISTORY) { free(U.hist[0]); memmove(U.hist, U.hist + 1, (HISTORY - 1) * sizeof(*U.hist)); memmove(U.scroll, U.scroll + 1, (HISTORY - 1) * sizeof(*U.scroll)); U.nhist--; }
	char *u = strdup(url);
	if (!u) return;
	U.scroll[U.nhist] = 0; U.hist[U.nhist++] = u; U.going_back = 0;
	load();
}
static void on_back(lv_event_t *e)
{
	(void)e;
	if (!U.nhist) return;
	free(U.hist[--U.nhist]);
	if (!U.nhist) { show_home(); return; }
	U.going_back = 1; load();
}
static void on_home(lv_event_t *e) { (void)e; while (U.nhist) free(U.hist[--U.nhist]); show_home(); }
static void on_reload(lv_event_t *e) { (void)e; if (U.nhist) { U.scroll[U.nhist - 1] = lv_obj_get_scroll_y(U.body); U.going_back = 1; load(); } }
static void on_pin(lv_event_t *e)
{
	(void)e;
	if (!U.nhist || U.loading || !U.page) return;
	const char *url = U.hist[U.nhist - 1];
	int i = pin_of(url);
	if (i >= 0) { free(U.pin[i].name); free(U.pin[i].url); memmove(&U.pin[i], &U.pin[i + 1], (--U.npin - i) * sizeof(pinned)); }
	else if (U.npin < PINS) { pinned p = { strdup(U.page->title && *U.page->title ? U.page->title : url), strdup(url) }; if (p.name && p.url) U.pin[U.npin++] = p; else { free(p.name); free(p.url); } }
	pins_save(); buttons();
}
static void on_leave(lv_event_t *e) { (void)e; void (*f)(void) = U.c.closed; bz_close(); if (f) f(); }
static void on_tile(lv_event_t *e) { go(lv_event_get_user_data(e)); }
static void show_page(bz_page *p)
{
	lv_obj_clean(U.body); U.view = NULL;
	drop_page();
	U.page = p; U.loading = 0;
	if (p->img.n && !(U.pics = calloc(p->img.n, sizeof(*U.pics)))) for (int i = 0; i < p->nitem; i++) if (p->item[i].type == BZ_IMG) p->item[i].type = BZ_RULE;
	U.npics = U.pics ? p->img.n : 0;
	char *u = strdup(p->url);
	if (u && U.nhist) { free(U.hist[U.nhist - 1]); U.hist[U.nhist - 1] = u; } else free(u);
	set_title(p->title);
	lv_obj_set_layout(U.body, LV_LAYOUT_NONE); lv_obj_set_style_pad_all(U.body, 0, 0);
	U.view = lv_obj_create(U.body);
	lv_obj_remove_style_all(U.view);
	lv_obj_set_width(U.view, lv_pct(100)); lv_obj_remove_flag(U.view, LV_OBJ_FLAG_SCROLLABLE); lv_obj_add_flag(U.view, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(U.view, view_draw, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_event_cb(U.view, view_tap, LV_EVENT_CLICKED, NULL);
	layout();
	lv_obj_update_layout(U.body);
	lv_obj_scroll_to_y(U.body, U.going_back && U.nhist ? U.scroll[U.nhist - 1] : 0, LV_ANIM_OFF);
	buttons();
}
static void tile(lv_obj_t *row, const char *name, uint32_t color, const char *url)
{
	int32_t w = lv_obj_get_width(U.root) >= 440 ? 130 : 138;
	lv_obj_t *t = box(row, lv_color_hex(color), 12), *l;
	lv_obj_set_size(t, w, 84); lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE); lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_style_bg_grad_color(t, lv_color_darken(lv_color_hex(color), 110), 0); lv_obj_set_style_bg_grad_dir(t, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_outline_width(t, 3, LV_STATE_PRESSED); lv_obj_set_style_outline_color(t, lv_color_white(), LV_STATE_PRESSED);
	l = label(t, name, U.c.bold, C_TEXT);
	lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); lv_obj_set_width(l, w - 20);
	lv_obj_set_style_max_height(l, 2 * lv_font_get_line_height(U.c.bold), 0); lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 10, -8);
	lv_obj_add_event_cb(t, on_tile, LV_EVENT_CLICKED, (void *)url);
}
static lv_obj_t *shelf(const char *name)
{
	label(U.body, name, U.c.bold, C_DIM);
	lv_obj_t *r = lv_obj_create(U.body);
	lv_obj_remove_style_all(r);
	lv_obj_set_size(r, lv_pct(100), 92); lv_obj_set_style_pad_all(r, 4, 0); lv_obj_set_style_pad_column(r, 10, 0);
	lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW); lv_obj_set_scroll_dir(r, LV_DIR_HOR); lv_obj_set_scroll_snap_x(r, LV_SCROLL_SNAP_START); lv_obj_set_scrollbar_mode(r, LV_SCROLLBAR_MODE_OFF);
	return r;
}
static void show_home(void)
{
	gen++; U.loading = 0;
	lv_obj_clean(U.body); U.view = NULL; drop_page();
	set_title("TV Browser");
	lv_obj_scroll_to_y(U.body, 0, LV_ANIM_OFF);
	lv_obj_set_style_pad_all(U.body, 10, 0); lv_obj_set_style_pad_row(U.body, 8, 0); lv_obj_set_flex_flow(U.body, LV_FLEX_FLOW_COLUMN);
	lv_obj_t *s = box(U.body, C_CARD, 22), *l;
	lv_obj_set_size(s, lv_pct(100), 44); lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE); lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_event_cb(s, on_search, LV_EVENT_CLICKED, NULL);
	l = label(s, "Search or type an address", U.c.body, C_DIM); lv_obj_align(l, LV_ALIGN_LEFT_MID, 18, 0);
	if (U.npin) { lv_obj_t *r = shelf("Pinned"); for (int i = 0; i < U.npin; i++) tile(r, U.pin[i].name, pin_colors[i % 6], U.pin[i].url); }
	lv_obj_t *r = shelf("Start here");
	for (unsigned i = 0; i < sizeof(tiles) / sizeof(*tiles); i++) tile(r, tiles[i].name, tiles[i].color, tiles[i].url);
	l = label(U.body, "Pages are shown as text and pictures. Videos on a page can be sent to an AirPlay TV.", U.c.small, C_DIM);
	lv_obj_set_width(l, lv_pct(100)); lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
	buttons();
}

/* ---- the TV panel ---- */
static void sheet_close(void) { if (U.sheet) lv_obj_delete_async(U.sheet); U.sheet = NULL; }
static void on_sheet_close(lv_event_t *e) { (void)e; if (bz_air_state().state == BZ_AIR_PIN) bz_air_pin(NULL); free(U.cast); U.cast = NULL; sheet_close(); }
static lv_obj_t *sheet(const char *title)       /* the panel, with an empty list in it */
{
	sheet_close();
	U.sheet = box(U.root, C_BG, 0);
	lv_obj_set_size(U.sheet, lv_pct(100), lv_pct(100)); lv_obj_add_flag(U.sheet, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE);
	lv_obj_align(label(U.sheet, title, U.c.head, C_TEXT), LV_ALIGN_TOP_LEFT, 12, 12);
	lv_obj_t *c = button(U.sheet, "Close", C_CARD, on_sheet_close, NULL), *l = lv_obj_create(U.sheet);
	lv_obj_set_size(c, 70, 34); lv_obj_align(c, LV_ALIGN_TOP_RIGHT, -8, 8);
	lv_obj_remove_style_all(l);
	lv_obj_set_size(l, lv_pct(100), lv_obj_get_height(U.root) - 52); lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_pad_all(l, 12, 0); lv_obj_set_style_pad_row(l, 8, 0); lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
	return l;
}
static void on_tv(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (i < U.ntv && U.cast) { bz_air_play(&U.tv[i], U.cast); free(U.cast); U.cast = NULL; show_sheet_air(); }
}
static void on_look(lv_event_t *e) { (void)e; char *c = U.cast; U.cast = NULL; if (c) show_tvs(c); free(c); }
static void list_tvs(void)
{
	lv_obj_t *l = sheet("Send to TV"), *b;
	for (int i = 0; i < U.ntv; i++) { b = button(l, U.tv[i].name, C_CARD, on_tv, (void *)(intptr_t)i); lv_obj_set_size(b, lv_pct(100), 46); }
	if (U.looking) label(l, U.ntv ? "Looking for more..." : "Looking for TVs...", U.c.body, C_DIM);
	else {
		if (!U.ntv) { b = label(l, "No AirPlay TV was found. It has to be on, and on the same Wi-Fi.", U.c.body, C_DIM); lv_obj_set_width(b, lv_pct(100)); }
		b = button(l, "Look again", C_GO, on_look, NULL); lv_obj_set_size(b, lv_pct(100), 40);
	}
}
static void show_tvs(const char *url)
{
	char *u = strdup(url);
	free(U.cast); U.cast = u; U.looking = 1;
	ask_for(J_FIND, NULL, 0, 0);
	list_tvs();
}
static void on_pin_key(lv_event_t *e)
{
	lv_obj_t *ta = lv_event_get_user_data(e);
	if (strlen(lv_textarea_get_text(ta)) >= 4) bz_air_pin(lv_textarea_get_text(ta));
}
static void on_pause(lv_event_t *e) { (void)e; bz_air_pause(bz_air_state().state == BZ_AIR_PLAYING); }
static void on_stop(lv_event_t *e) { (void)e; bz_air_stop(); sheet_close(); }
static void show_sheet_air(void)
{
	bz_air_now a = bz_air_state();
	char t[160];
	lv_obj_t *l = sheet(a.tv), *b;
	U.air_shown = a.state;
	b = label(l, a.state == BZ_AIR_PLAYING ? "Playing" : a.state == BZ_AIR_PAUSED ? "Paused" : a.text, U.c.body, C_TEXT);
	lv_obj_set_width(b, lv_pct(100));
	if (a.state == BZ_AIR_PIN) {
		lv_obj_t *ta = lv_textarea_create(l);
		lv_textarea_set_one_line(ta, true); lv_textarea_set_accepted_chars(ta, "0123456789"); lv_textarea_set_max_length(ta, 8);
		lv_obj_set_width(ta, lv_pct(100)); lv_obj_set_style_text_font(ta, U.c.head, 0);
		b = button(l, "Pair", C_GO, on_pin_key, ta); lv_obj_set_size(b, lv_pct(100), 40);
		lv_obj_t *k = lv_keyboard_create(l);
		lv_obj_set_size(k, lv_pct(100), 210);
		lv_keyboard_set_mode(k, LV_KEYBOARD_MODE_NUMBER); lv_keyboard_set_textarea(k, ta);
		lv_obj_add_event_cb(ta, on_pin_key, LV_EVENT_READY, ta);
	} else if (a.state == BZ_AIR_PLAYING || a.state == BZ_AIR_PAUSED) {
		snprintf(t, sizeof(t), "%d:%02d / %d:%02d", (int)a.at / 60, (int)a.at % 60, (int)a.length / 60, (int)a.length % 60);
		U.status = label(l, t, U.c.head, C_TEXT);
		b = button(l, a.state == BZ_AIR_PAUSED ? "Play" : "Pause", C_GO, on_pause, NULL); lv_obj_set_size(b, lv_pct(100), 46);
	}
	if (a.state == BZ_AIR_WORKING || a.state == BZ_AIR_PLAYING || a.state == BZ_AIR_PAUSED) { b = button(l, "Stop", C_CARD, on_stop, NULL); lv_obj_set_size(b, lv_pct(100), 46); }
}
static void on_air_bar(lv_event_t *e) { (void)e; show_sheet_air(); }

/* ---- what the threads have done ---- */
static void tick(lv_timer_t *t)
{
	done d[2]; int got[2], idle;
	(void)t;
	pthread_mutex_lock(&mu);
	for (int i = 0; i < 2; i++) { got[i] = has[i]; if (got[i]) { d[i] = ready[i]; memset(&ready[i], 0, sizeof(done)); has[i] = 0; pthread_cond_broadcast(&cv); } }
	idle = !busy[0] && !todo.kind;
	pthread_mutex_unlock(&mu);
	if (got[0]) {
		if (d[0].gen != gen) drop(&d[0]);
		else if (d[0].kind == J_PAGE) show_page(d[0].page);
		else if (d[0].kind == J_PIC && d[0].ref < U.npics) {
			pic *p = &U.pics[d[0].ref];
			int32_t before = U.height, top = lv_obj_get_scroll_y(U.body), at = 0;
			for (int i = 0; i < U.nf; i++) if (U.f[i].run < 0 && U.page->item[U.f[i].item].type == BZ_IMG && U.page->item[U.f[i].item].ref == d[0].ref) { at = U.f[i].y + U.f[i].h; break; }
			p->state = 3;
			if (d[0].pix) {
				p->state = 2;
				p->d.header.magic = LV_IMAGE_HEADER_MAGIC; p->d.header.cf = LV_COLOR_FORMAT_RGB565; p->d.header.w = d[0].w; p->d.header.h = d[0].h; p->d.header.stride = d[0].w * 2;
				p->d.data_size = d[0].w * d[0].h * 2; p->d.data = (const uint8_t *)d[0].pix;
				U.kept += p->d.data_size;
			}
			layout();
			lv_obj_update_layout(U.body);
			if (at <= top && top) lv_obj_scroll_by(U.body, 0, before - U.height, LV_ANIM_OFF);     /* what is being read stays where it is */
		} else drop(&d[0]);
	}
	if (got[1]) { memcpy(U.tv, d[1].tv, sizeof(U.tv)); U.ntv = d[1].ntv; U.looking = 0; if (U.sheet && U.cast) list_tvs(); }
	if (idle && !got[0]) next_pic();
	bz_air_now a = bz_air_state();
	if (U.sheet && !U.cast) {
		if (a.state == BZ_AIR_IDLE) sheet_close();
		else if (a.state != U.air_shown) show_sheet_air();
		else if (a.state == BZ_AIR_PLAYING && U.status) lv_label_set_text_fmt(U.status, "%d:%02d / %d:%02d", (int)a.at / 60, (int)a.at % 60, (int)a.length / 60, (int)a.length % 60);
	}
	lv_obj_t *strip = lv_obj_get_child(U.root, 1);          /* "Playing on ...": there on every page while the TV plays */
	int on = a.state == BZ_AIR_PLAYING || a.state == BZ_AIR_PAUSED || a.state == BZ_AIR_WORKING || a.state == BZ_AIR_PIN;
	if (on == lv_obj_has_flag(strip, LV_OBJ_FLAG_HIDDEN)) { if (on) { lv_label_set_text_fmt(lv_obj_get_child(strip, 0), "On %s: tap for controls", a.tv); lv_obj_remove_flag(strip, LV_OBJ_FLAG_HIDDEN); } else lv_obj_add_flag(strip, LV_OBJ_FLAG_HIDDEN); }
}
static void resized(lv_event_t *e) { (void)e; if (U.view) layout(); }
lv_obj_t *bz_open(lv_obj_t *parent, const bz_config *c)
{
	char p[300];
	if (U.root) bz_close();
	memset(&U, 0, sizeof(U));
	U.c = *c;
	if (!U.c.body) U.c.body = LV_FONT_DEFAULT;
	if (!U.c.bold) U.c.bold = U.c.body;
	if (!U.c.head) U.c.head = U.c.bold;
	if (!U.c.small) U.c.small = U.c.body;
	if (path_of(".tidepool-tv-pairings", p, sizeof(p))) bz_air_conf(p);
	pins_load();
	U.root = box(parent, C_BG, 0);
	lv_obj_set_size(U.root, lv_pct(100), lv_pct(100)); lv_obj_remove_flag(U.root, LV_OBJ_FLAG_SCROLLABLE); lv_obj_set_flex_flow(U.root, LV_FLEX_FLOW_COLUMN);
	lv_obj_t *h = box(U.root, C_BAR, 0), *b;
	lv_obj_set_size(h, lv_pct(100), 38); lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE);
	U.title = label(h, "", U.c.bold, C_TEXT);
	lv_label_set_long_mode(U.title, LV_LABEL_LONG_DOT); lv_obj_set_size(U.title, lv_pct(72), lv_font_get_line_height(U.c.bold)); lv_obj_align(U.title, LV_ALIGN_LEFT_MID, 12, 0);
	b = button(h, "Exit", C_CARD, on_leave, NULL); lv_obj_set_size(b, 52, 28); lv_obj_align(b, LV_ALIGN_RIGHT_MID, -6, 0);
	b = button(U.root, "", C_GO, on_air_bar, NULL); lv_obj_set_size(b, lv_pct(100), 28); lv_obj_set_style_radius(b, 0, 0); lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
	U.body = lv_obj_create(U.root);
	lv_obj_remove_style_all(U.body);
	lv_obj_set_width(U.body, lv_pct(100)); lv_obj_set_flex_grow(U.body, 1); lv_obj_set_scroll_dir(U.body, LV_DIR_VER);
	lv_obj_add_event_cb(U.body, resized, LV_EVENT_SIZE_CHANGED, NULL);
	U.bar = box(U.root, C_BAR, 0);
	lv_obj_set_size(U.bar, lv_pct(100), 46); lv_obj_set_flex_flow(U.bar, LV_FLEX_FLOW_ROW); lv_obj_set_style_pad_all(U.bar, 5, 0); lv_obj_set_style_pad_column(U.bar, 5, 0); lv_obj_remove_flag(U.bar, LV_OBJ_FLAG_SCROLLABLE);
	static const struct { const char *n; lv_event_cb_t f; } keys[] = { { "Back", on_back }, { "Home", on_home }, { "Search", on_search }, { "Reload", on_reload }, { "Pin", on_pin } };
	for (int i = 0; i < 5; i++) { b = button(U.bar, keys[i].n, C_CARD, keys[i].f, NULL); lv_obj_set_height(b, lv_pct(100)); lv_obj_set_flex_grow(b, 1); U.save = b; }
	lv_obj_update_layout(U.root);
	show_home();
	U.timer = lv_timer_create(tick, 60, NULL);
	return U.root;
}
void bz_close(void)
{
	if (!U.root) return;
	gen++;
	if (bz_air_state().state == BZ_AIR_PIN) bz_air_pin(NULL);
	lv_timer_delete(U.timer);
	U.view = NULL;
	lv_obj_add_flag(U.root, LV_OBJ_FLAG_HIDDEN);
	lv_obj_delete_async(U.root);            /* later: it may be one of its own buttons that asked */
	lv_obj_clean(U.body);
	drop_page(); free(U.f); free(U.cast);
	while (U.nhist) free(U.hist[--U.nhist]);
	while (U.npin) { U.npin--; free(U.pin[U.npin].name); free(U.pin[U.npin].url); }
	memset(&U, 0, sizeof(U));
}
