/* HTML to a flat list of texts, pictures, videos and search boxes. No scripts and no styles: it reads the words, in order. */
#define _GNU_SOURCE
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "bz.h"

#define TEXT_MAX (400 << 10)            /* of words on one page */
#define ITEMS_MAX 6000
#define LIST_MAX 4000
#define VIDEOS_MAX 24

typedef struct { bz_page *p; const char *s, *e; int bold, head, pre, list, link, sp, open, gap, form, latin; char *base; } st;

static int grow(void *pp, int *cap, int n, size_t size)
{
	void **p = pp;
	if (n < *cap) return 1;
	int c = *cap ? *cap * 2 : 32;
	void *q = realloc(*p, c * size);
	if (!q) return 0;
	*p = q; *cap = c;
	return 1;
}
static int add(bz_list *l, char *s, int max)    /* takes s. The place, or -1 */
{
	if (!s) return -1;
	if (l->n >= max || !grow(&l->v, &l->cap, l->n, sizeof(*l->v))) { free(s); return -1; }
	l->v[l->n] = s;
	return l->n++;
}
static int utf8(char *o, unsigned c)
{
	if (!c || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) c = 0xfffd;
	if (c < 0x80) { o[0] = c; return 1; }
	if (c < 0x800) { o[0] = 0xc0 | c >> 6; o[1] = 0x80 | (c & 63); return 2; }
	if (c < 0x10000) { o[0] = 0xe0 | c >> 12; o[1] = 0x80 | (c >> 6 & 63); o[2] = 0x80 | (c & 63); return 3; }
	o[0] = 0xf0 | c >> 18; o[1] = 0x80 | (c >> 12 & 63); o[2] = 0x80 | (c >> 6 & 63); o[3] = 0x80 | (c & 63); return 4;
}
static unsigned win1252(unsigned c)
{
	static const unsigned short t[32] = { 0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
		0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178 };
	return c >= 0x80 && c < 0xa0 ? t[c - 0x80] : c;
}
static const struct { const char *n; unsigned short c; } ents[] = {
	{ "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xa0 }, { "copy", 0xa9 }, { "reg", 0xae }, { "trade", 0x2122 },
	{ "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "sbquo", 0x201a }, { "ldquo", 0x201c }, { "rdquo", 0x201d }, { "bdquo", 0x201e },
	{ "hellip", 0x2026 }, { "bull", 0x2022 }, { "middot", 0xb7 }, { "laquo", 0xab }, { "raquo", 0xbb }, { "lsaquo", 0x2039 }, { "rsaquo", 0x203a },
	{ "larr", 0x2190 }, { "uarr", 0x2191 }, { "rarr", 0x2192 }, { "darr", 0x2193 }, { "times", 0xd7 }, { "divide", 0xf7 }, { "deg", 0xb0 }, { "plusmn", 0xb1 },
	{ "frac12", 0xbd }, { "frac14", 0xbc }, { "frac34", 0xbe }, { "sup2", 0xb2 }, { "sup3", 0xb3 }, { "micro", 0xb5 }, { "para", 0xb6 }, { "sect", 0xa7 },
	{ "euro", 0x20ac }, { "pound", 0xa3 }, { "yen", 0xa5 }, { "cent", 0xa2 }, { "iexcl", 0xa1 }, { "iquest", 0xbf }, { "ensp", ' ' }, { "emsp", ' ' }, { "thinsp", ' ' },
	{ "agrave", 0xe0 }, { "aacute", 0xe1 }, { "acirc", 0xe2 }, { "atilde", 0xe3 }, { "auml", 0xe4 }, { "aring", 0xe5 }, { "aelig", 0xe6 }, { "ccedil", 0xe7 },
	{ "egrave", 0xe8 }, { "eacute", 0xe9 }, { "ecirc", 0xea }, { "euml", 0xeb }, { "igrave", 0xec }, { "iacute", 0xed }, { "icirc", 0xee }, { "iuml", 0xef },
	{ "ntilde", 0xf1 }, { "ograve", 0xf2 }, { "oacute", 0xf3 }, { "ocirc", 0xf4 }, { "otilde", 0xf5 }, { "ouml", 0xf6 }, { "oslash", 0xf8 },
	{ "ugrave", 0xf9 }, { "uacute", 0xfa }, { "ucirc", 0xfb }, { "uuml", 0xfc }, { "yacute", 0xfd }, { "szlig", 0xdf },
	{ "Agrave", 0xc0 }, { "Aacute", 0xc1 }, { "Auml", 0xc4 }, { "Aring", 0xc5 }, { "AElig", 0xc6 }, { "Ccedil", 0xc7 }, { "Egrave", 0xc8 }, { "Eacute", 0xc9 },
	{ "Ntilde", 0xd1 }, { "Oacute", 0xd3 }, { "Ouml", 0xd6 }, { "Oslash", 0xd8 }, { "Uacute", 0xda }, { "Uuml", 0xdc }, { "shy", 0xad }, { "zwnj", 0xad }, { "zwj", 0xad } };
/* The next character of the page as UTF-8 in o; how many bytes that is. Moves *s. */
static int next(st *t, const char **s, const char *e, char *o)
{
	const unsigned char *u = (const unsigned char *)*s;
	size_t left = e - *s;
	if (*u == '&' && left > 2) {
		if (u[1] == '#') {
			int hex = (u[2] | 32) == 'x', i = hex ? 3 : 2, b = i;
			unsigned c = 0;
			for (; i < (int)left && i < 12 && (hex ? isxdigit(u[i]) : isdigit(u[i])); i++) if (c < 0x200000) c = c * (hex ? 16 : 10) + (isdigit(u[i]) ? u[i] - '0' : (u[i] | 32) - 'a' + 10);
			if (i > b) { if (i < (int)left && u[i] == ';') i++; *s += i; return utf8(o, win1252(c)); }
		} else for (unsigned i = 0; i < sizeof(ents) / sizeof(*ents); i++) {
			size_t n = strlen(ents[i].n);
			if (left > n + 1 && !memcmp(u + 1, ents[i].n, n) && u[n + 1] == ';') { *s += n + 2; return ents[i].c == 0xad ? 0 : utf8(o, ents[i].c); }
		}
	}
	if (*u < 0x80) { *o = *u; (*s)++; return 1; }
	if (t->latin) { (*s)++; return utf8(o, win1252(*u)); }
	int n = *u >= 0xf0 && *u < 0xf5 ? 4 : *u >= 0xe0 && *u < 0xf0 ? 3 : *u >= 0xc2 && *u < 0xe0 ? 2 : 0;
	int ok = n && (size_t)n <= left;
	for (int i = 1; ok && i < n; i++) if ((u[i] & 0xc0) != 0x80) ok = 0;
	if (!ok) { (*s)++; return utf8(o, 0xfffd); }
	memcpy(o, u, n); *s += n;
	return n;
}
static char *decode(st *t, const char *s, size_t n)
{
	const char *e = s + n;
	char *o = malloc(n * 3 + 5), *q = o;            /* a byte becomes three at most */
	if (!o) return NULL;
	while (s < e) { q += next(t, &s, e, q); }
	*q = 0;
	return o;
}

/* ---- building the list ---- */
static bz_item *item(st *t, int type)
{
	bz_page *p = t->p;
	if (p->nitem >= ITEMS_MAX || !grow(&p->item, &p->capitem, p->nitem, sizeof(bz_item))) { p->cut = 1; return NULL; }
	bz_item *i = &p->item[p->nitem++];
	*i = (bz_item){ .type = type, .indent = t->list > 6 ? 6 : t->list, .gap = t->gap, .r0 = p->nrun, .ref = -1 };
	t->gap = 0;
	return i;
}
static void put(st *t, const char *b, int n)
{
	bz_page *p = t->p;
	int style = (t->bold ? BZ_BOLD : 0) | (t->head ? BZ_HEAD : 0) | (t->pre ? BZ_PRE : 0);
	if (p->ntext + n + 1 > TEXT_MAX) { p->cut = 1; return; }
	if (!t->open) { if (!item(t, BZ_TEXT)) return; t->open = 1; }
	bz_item *i = &p->item[p->nitem - 1];
	bz_run *r = i->nr ? &p->run[p->nrun - 1] : NULL;
	if (!r || r->style != style || r->link != t->link) {
		if (!grow(&p->run, &p->caprun, p->nrun, sizeof(bz_run))) return;
		r = &p->run[p->nrun++]; *r = (bz_run){ p->ntext, 0, t->link, style }; i->nr++;
	}
	if (p->ntext + n + 1 > p->captext) {
		uint32_t c = p->captext ? p->captext * 2 : 8192;
		char *q = realloc(p->text, c);
		if (!q) return;
		p->text = q; p->captext = c;
	}
	memcpy(p->text + p->ntext, b, n); p->ntext += n; r->len += n;
}
static void words(st *t, const char *s, const char *e)
{
	char o[4];
	while (s < e) {
		if (!t->pre && (*s == ' ' || *s == '\n' || *s == '\t' || *s == '\r' || *s == '\f')) { t->sp = 1; s++; continue; }
		int n = next(t, &s, e, o);
		if (n == 1 && (unsigned char)o[0] < ' ' && o[0] != '\n') { if (o[0] != '\t') continue; o[0] = ' '; }
		if (!n) continue;
		if (t->sp && t->open) put(t, " ", 1);
		t->sp = 0;
		put(t, o, n);
	}
}
static void block(st *t, int gap) { t->open = 0; t->sp = 0; if (gap > t->gap) t->gap = gap; }

/* ---- tags ---- */
typedef struct { char name[16]; int close; const char *a, *e; } tag;    /* a..e: its attributes */
static const char *find_attr(const tag *g, const char *want, size_t *n)
{
	const char *s = g->a;
	size_t wl = strlen(want);
	while (s < g->e) {
		while (s < g->e && (isspace((unsigned char)*s) || *s == '/')) s++;
		const char *k = s, *v = s; size_t kl, vl = 0;
		while (s < g->e && !isspace((unsigned char)*s) && *s != '=' && *s != '/') s++;
		kl = s - k;
		while (s < g->e && isspace((unsigned char)*s)) s++;
		if (s < g->e && *s == '=') {
			s++;
			while (s < g->e && isspace((unsigned char)*s)) s++;
			if (s < g->e && (*s == '"' || *s == '\'')) { char q = *s++; v = s; while (s < g->e && *s != q) s++; vl = s - v; if (s < g->e) s++; }
			else { v = s; while (s < g->e && !isspace((unsigned char)*s)) s++; vl = s - v; }
		} else if (!kl) { s++; continue; }
		if (kl == wl && !strncasecmp(k, want, wl)) { *n = vl; return v; }
	}
	return NULL;
}
static char *attr(st *t, const tag *g, const char *want) { size_t n; const char *v = find_attr(g, want, &n); return v ? decode(t, v, n) : NULL; }
static int attr_num(const tag *g, const char *want) { size_t n; const char *v = find_attr(g, want, &n); int x = 0; for (size_t i = 0; v && i < n && isdigit((unsigned char)v[i]) && x < 100000; i++) x = x * 10 + v[i] - '0'; return x; }
/* reads one tag at s (a '<'); where it ends, or NULL if it is not one */
static const char *read_tag(const char *s, const char *e, tag *g)
{
	int n = 0;
	s++; g->close = 0;
	if (s < e && *s == '/') { g->close = 1; s++; }
	if (s >= e || !isalpha((unsigned char)*s)) return NULL;
	for (; s < e && !isspace((unsigned char)*s) && *s != '>' && *s != '/'; s++) if (n < 15) g->name[n++] = tolower((unsigned char)*s);
	g->name[n] = 0; g->a = s;
	for (char q = 0; s < e; s++) {
		if (q) { if (*s == q) q = 0; }
		else if (*s == '"' || *s == '\'') { const char *b = s; while (b > g->a && isspace((unsigned char)b[-1])) b--; if (b > g->a && b[-1] == '=') q = *s; }
		else if (*s == '>') break;
	}
	g->e = s;
	return s < e ? s + 1 : e;
}
static int is(const char *n, const char *list) { char b[20]; snprintf(b, sizeof(b), " %s ", n); return !!strstr(list, b); }
static const char *raw_end(const char *s, const char *e, const char *name)      /* at "</name", or e */
{
	size_t n = strlen(name);
	for (; (s = memchr(s, '<', e - s)); s++) if ((size_t)(e - s) > n + 2 && s[1] == '/' && !strncasecmp(s + 2, name, n)) return s;
	return e;
}
static const char *skip(const char *s, const char *e, const char *name)         /* after the end of the element that has just begun */
{
	tag g;
	for (int depth = 1; (s = memchr(s, '<', e - s)); ) {
		if (e - s > 3 && !memcmp(s, "<!--", 4)) { const char *x = memmem(s + 4, e - s - 4, "-->", 3); if (!x) return e; s = x + 3; continue; }
		const char *x = read_tag(s, e, &g);
		if (!x) { s++; continue; }
		s = x;
		if (!g.close && is(g.name, " script style ")) { if (strcmp(g.name, name)) s = raw_end(s, e, g.name); continue; }
		if (!strcmp(g.name, name) && (depth += g.close ? -1 : 1) == 0) return s;
	}
	return e;
}
static void video(st *t, char *u)               /* takes u */
{
	char *r = u ? bz_resolve(t->base, u) : NULL;
	free(u);
	for (int i = 0; r && i < t->p->video.n; i++) if (!strcmp(t->p->video.v[i], r)) { free(r); return; }
	if (r) add(&t->p->video, r, VIDEOS_MAX);
}
/* addresses of videos in the scripts of a page: "https:\/\/...mp4" */
static void dig(st *t, const char *s, const char *e)
{
	static const char *const x[] = { ".mp4", ".m3u8" };
	for (int k = 0; k < 2; k++) for (const char *f = s; (f = memmem(f, e - f, x[k], strlen(x[k]))); f++) {
		const char *a = f, *b = f;
		while (a > s && f - a < 2000 && !strchr("\"'<> \n", a[-1])) a--;
		while (b < e && b - f < 2000 && *b && !strchr("\"'<> \n", *b)) b++;
		if (b < e && b - a > 12 && !strncmp(a, "http", 4)) {
			char *u = malloc(b - a + 1), *q = u;
			if (!u) return;
			while (a < b) {
				if (a[0] == '\\' && b - a > 5 && !strncasecmp(a, "\\u0026", 6)) { *q++ = '&'; a += 6; }
				else if (a[0] == '\\' && b - a > 1 && a[1] == '/') a++;
				else if (a[0] == '\\') break;
				else *q++ = *a++;
			}
			*q = 0;
			if (bz_is_video(u)) video(t, u); else free(u);
		}
	}
}
static void meta(st *t, const tag *g)
{
	char *p = attr(t, g, "property"), *c = attr(t, g, "content"), *h = attr(t, g, "http-equiv");
	if (!p) p = attr(t, g, "name");
	if (p && c && (!strncmp(p, "og:video", 8) || !strcmp(p, "twitter:player:stream")) && bz_is_video(c)) { video(t, c); c = NULL; }
	if (h && c && !strcasecmp(h, "refresh") && atoi(c) < 10 && !t->p->refresh) {
		char *u = strcasestr(c, "url=");
		if (u) { u += 4; if (*u == '"' || *u == '\'') { u[strcspn(u + 1, "\"'") + 1] = 0; u++; } t->p->refresh = bz_resolve(t->base, u); }
	}
	free(p); free(c); free(h);
}
static void picture(st *t, const tag *g)
{
	size_t n;
	char *u = attr(t, g, "data-src"), *alt, *r;
	int w = attr_num(g, "width"), h = attr_num(g, "height");
	if (!u) u = attr(t, g, "src");
	if ((!u || !strncmp(u, "data:", 5)) && find_attr(g, "srcset", &n)) { free(u); u = attr(t, g, "srcset"); if (u) u[strcspn(u, ", ")] = 0; }
	r = u ? bz_resolve(t->base, u) : NULL;
	free(u);
	alt = attr(t, g, "alt");
	if (!r || strcasestr(r, ".svg") || (w && w < 24) || (h && h < 24)) {
		if (alt && t->link >= 0) words(t, alt, alt + strlen(alt));      /* a link needs something to tap */
	} else {
		block(t, 4);
		int link = t->link, k = add(&t->p->img, r, LIST_MAX);
		r = NULL;
		if (k >= 0) {
			t->link = link;
			put(t, alt && *alt ? alt : "Picture", alt && *alt ? (int)strnlen(alt, 200) : 7);
			if (t->open) { bz_item *i = &t->p->item[t->p->nitem - 1]; i->type = BZ_IMG; i->ref = k; i->w = w; i->h = h; }
			block(t, 4);
		}
	}
	free(r); free(alt);
}
static void input(st *t, const tag *g)
{
	char *type = attr(t, g, "type"), *name = attr(t, g, "name"), *value = attr(t, g, "value"), *hint = attr(t, g, "placeholder");
	bz_form *f = t->form >= 0 ? &t->p->form[t->form] : NULL;
	if (f && name && type && !strcasecmp(type, "hidden")) {
		char *a = bz_quote(name), *b = bz_quote(value ? value : ""), *n = NULL;
		if (a && b && asprintf(&n, "%s%s=%s&", f->hidden ? f->hidden : "", a, b) >= 0) { free(f->hidden); f->hidden = n; }
		free(a); free(b);
	} else if (f && name && !f->name && (!type || !*type || !strcasecmp(type, "text") || !strcasecmp(type, "search"))) {
		block(t, 6);
		t->link = -1;
		put(t, hint && *hint ? hint : "Search", hint && *hint ? (int)strnlen(hint, 60) : 6);
		if (t->open) { bz_item *i = &t->p->item[t->p->nitem - 1]; i->type = BZ_INPUT; i->ref = t->form; f->name = name; name = NULL; }
		block(t, 6);
	}
	free(type); free(name); free(value); free(hint);
}
static const char *element(st *t, tag *g, const char *s)        /* where to go on */
{
	bz_page *p = t->p;
	const char *n = g->name, *v; size_t vl;
	int c = g->close;
	if (!c) {
		if (!strcmp(n, "script")) { const char *x = raw_end(s, t->e, n); dig(t, s, x); return x; }
		if (!strcmp(n, "title") && !p->title) {
			const char *x = raw_end(s, t->e, n);
			while (s < x && isspace((unsigned char)*s)) s++;
			p->title = decode(t, s, x - s);
			for (char *q = p->title; q && *q; q++) if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
			return x;
		}
		if (is(n, " style textarea title ")) return raw_end(s, t->e, n);
		if (is(n, " svg template select iframe object canvas dialog ")) return s[-1] == '>' && s[-2] == '/' ? s : skip(s, t->e, n);
		if (!is(n, " img input br hr meta link source base body html ") &&
		    (find_attr(g, "hidden", &vl) || ((v = find_attr(g, "style", &vl)) && (memmem(v, vl, "display:none", 12) || memmem(v, vl, "display: none", 13))))) return skip(s, t->e, n);
	}
	if (!strcmp(n, "a")) {
		t->link = -1;
		if (!c) {
			char *h = attr(t, g, "href"), *d, *r;
			if (h && (d = strstr(h, "duckduckgo.com/l/?uddg="))) {  /* the search page's links go through its counter, which needs scripts */
				char *q = h; d += 23;
				for (; *d && *d != '&'; d++) { int x; if (*d == '%' && isxdigit((unsigned char)d[1]) && isxdigit((unsigned char)d[2]) && sscanf(d + 1, "%2x", &x) == 1) { *q++ = x; d += 2; } else *q++ = *d; }
				*q = 0;
			}
			r = h ? bz_resolve(t->base, h) : NULL;
			free(h);
			if (r) t->link = add(&p->link, r, LIST_MAX);
		}
	} else if (is(n, " b strong th dt ")) {
		if (!strcmp(n, "dt")) block(t, 4); else if (!strcmp(n, "th")) t->sp = 1;
		if (!c) t->bold++; else if (t->bold) t->bold--;
	} else if (n[0] == 'h' && n[1] >= '1' && n[1] <= '6' && !n[2]) { block(t, 10); t->head = !c; }
	else if (!strcmp(n, "br")) { t->sp = 0; if (t->open) put(t, "\n", 1); }
	else if (!strcmp(n, "hr")) { block(t, 6); item(t, BZ_RULE); block(t, 6); }
	else if (!strcmp(n, "pre")) { block(t, 8); t->pre = !c; if (!c && s < t->e && *s == '\n') s++; }
	else if (is(n, " ul ol dl ")) { block(t, t->list ? 0 : 6); if (!c) t->list++; else if (t->list) t->list--; }
	else if (!strcmp(n, "li")) { block(t, 3); if (!c) { int l = t->link; t->link = -1; put(t, "\xe2\x80\xa2 ", 4); t->link = l; } }
	else if (is(n, " p blockquote figure ")) block(t, 8);
	else if (is(n, " td ")) t->sp = 1;
	else if (!strcmp(n, "form")) {
		block(t, 2); t->form = -1;
		char *m = c ? NULL : attr(t, g, "method"), *a = c ? NULL : attr(t, g, "action");
		if (!c && (!m || strcasecmp(m, "post")) && grow(&p->form, &p->capform, p->nform, sizeof(bz_form))) {
			char *to = bz_resolve(t->base, a && *a ? a : p->url);
			if (to) { p->form[p->nform] = (bz_form){ .action = to }; t->form = p->nform++; }
		}
		free(m); free(a);
	} else if (is(n, " div section article header footer nav main aside table tr dd fieldset figcaption address center details summary body button label ")) {
		if (!is(n, " button label ")) block(t, 2); else t->sp = 1;
	} else if (c) return s;
	else if (!strcmp(n, "img")) picture(t, g);
	else if (!strcmp(n, "input")) input(t, g);
	else if (!strcmp(n, "meta")) meta(t, g);
	else if (!strcmp(n, "base")) { char *h = attr(t, g, "href"), *r = h ? bz_resolve(p->url, h) : NULL; if (r) { free(t->base); t->base = r; } free(h); }
	else if (is(n, " video source ")) {
		char *u = attr(t, g, "src"), *y = attr(t, g, "type");
		if (u && ((y && (!strncasecmp(y, "video/mp4", 9) || strcasestr(y, "mpegurl"))) || (!y && !strcmp(n, "video")) || bz_is_video(u))) { video(t, u); u = NULL; }
		free(u); free(y);
	}
	return s;
}
static bz_page *blank(const char *url)
{
	bz_page *p = calloc(1, sizeof(*p));
	if (p && !(p->url = strdup(url))) { free(p); p = NULL; }
	return p;
}
/* the videos go to the top, where the thumb is */
static void videos_first(bz_page *p)
{
	int n = 0;
	for (int i = 0; i < p->link.n; i++) if (bz_is_video(p->link.v[i])) {
		int k = 0;
		while (k < p->video.n && strcmp(p->video.v[k], p->link.v[i])) k++;
		if (k == p->video.n) add(&p->video, strdup(p->link.v[i]), VIDEOS_MAX);
	}
	if (!p->video.n) return;
	bz_item *v = malloc((p->nitem + p->video.n) * sizeof(*v));
	if (!v) return;
	for (; n < p->video.n; n++) v[n] = (bz_item){ .type = BZ_VIDEO, .gap = 6, .ref = n };
	if (p->nitem) memcpy(v + n, p->item, p->nitem * sizeof(*v));
	free(p->item); p->item = v; p->nitem += n; p->capitem = p->nitem;
}
bz_page *bz_parse(const char *html, size_t len, const char *type, const char *url)
{
	st t = { .p = blank(url), .s = html, .e = html + len, .link = -1, .form = -1, .base = strdup(url) };
	const char *s = html, *b;
	tag g;
	if (!t.p || !t.base) { bz_page_free(t.p); free(t.base); return NULL; }
	size_t top = len < 2048 ? len : 2048;
	char *h = strndup(html, top);
	t.latin = (type && (strcasestr(type, "8859-1") || strcasestr(type, "1252"))) || (h && !(type && strcasestr(type, "utf-8")) && (strcasestr(h, "charset=iso-8859-1") || strcasestr(h, "charset=\"iso-8859-1") || strcasestr(h, "charset=windows-1252") || strcasestr(h, "charset=\"windows-1252")));
	free(h);
	if (type && !strncasecmp(type, "text/plain", 10)) { t.pre = 1; words(&t, s, t.e); s = t.e; }
	while (s < t.e) {
		b = memchr(s, '<', t.e - s);
		if (!b) b = t.e;
		if (b > s) words(&t, s, b);
		if (b >= t.e || t.p->cut) break;
		if (t.e - b > 3 && !memcmp(b, "<!--", 4)) { s = memmem(b + 4, t.e - b - 4, "-->", 3); s = s ? s + 3 : t.e; continue; }
		if (t.e - b > 1 && (b[1] == '!' || b[1] == '?')) { s = memchr(b, '>', t.e - b); s = s ? s + 1 : t.e; continue; }
		s = read_tag(b, t.e, &g);
		if (!s) { words(&t, "&lt;", "&lt;" + 4); s = b + 1; continue; }
		s = element(&t, &g, s);
	}
	/* a point of a list with nothing after it says nothing */
	int k = 0;
	for (int i = 0; i < t.p->nitem; i++) {
		bz_item *x = &t.p->item[i];
		if (x->type == BZ_TEXT && x->nr == 1 && t.p->run[x->r0].len == 4 && !memcmp(t.p->text + t.p->run[x->r0].off, "\xe2\x80\xa2 ", 4)) continue;
		t.p->item[k++] = *x;
	}
	t.p->nitem = k;
	videos_first(t.p);
	free(t.base);
	return t.p;
}
bz_page *bz_message(const char *url, const char *title, const char *text)
{
	st t = { .p = blank(url), .link = -1, .form = -1 };
	if (!t.p) return NULL;
	t.p->title = strdup(title);
	t.head = 1; put(&t, title, strlen(title)); block(&t, 8);
	t.head = 0; put(&t, text, strlen(text));
	return t.p;
}
bz_page *bz_video_page(const char *url)
{
	bz_page *p = bz_message(url, "Video", "The iPod cannot show this itself. Tap it to play it on your TV.");
	if (p) { add(&p->video, strdup(url), VIDEOS_MAX); videos_first(p); }
	return p;
}
void bz_page_free(bz_page *p)
{
	if (!p) return;
	bz_list *l[3] = { &p->link, &p->img, &p->video };
	for (int k = 0; k < 3; k++) { for (int i = 0; i < l[k]->n; i++) free(l[k]->v[i]); free(l[k]->v); }
	for (int i = 0; i < p->nform; i++) { free(p->form[i].action); free(p->form[i].hidden); free(p->form[i].name); }
	free(p->form); free(p->url); free(p->title); free(p->refresh); free(p->text); free(p->run); free(p->item); free(p);
}
