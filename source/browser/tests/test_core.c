/* Addresses, HTML, downloads and AirPlay, without a screen.   test_core unit | get URL [ca.pem] | page FILE | find | cast ADDRESS PORT FEATURES FLAGS PIN CONF URL */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../bz.h"
static int failed, passed;
static void same(const char *what, char *got, const char *want)
{
	if ((!got && !want) || (got && want && !strcmp(got, want))) passed++; else { failed++; printf("FAIL %s: got %s, wanted %s\n", what, got ? got : "(null)", want ? want : "(null)"); }
	free(got);
}
static void yes(const char *what, int ok) { if (ok) passed++; else { failed++; printf("FAIL %s\n", what); } }
static void dump(const bz_page *p)
{
	printf("title: %s\n", p->title ? p->title : "-");
	for (int i = 0; i < p->nitem; i++) {
		const bz_item *it = &p->item[i];
		printf("%s%*s", (const char *[]){ "text ", "img  ", "rule ", "video", "input" }[it->type], it->indent * 2 + 1, "");
		if (it->type == BZ_VIDEO) printf("%s", p->video.v[it->ref]);
		for (uint32_t r = it->r0; r < it->r0 + it->nr; r++) printf("[%.*s|%d|%s]", (int)p->run[r].len, p->text + p->run[r].off, p->run[r].style, p->run[r].link >= 0 ? p->link.v[p->run[r].link] : "");
		puts("");
	}
}
static bz_page *P(const char *h) { return bz_parse(h, strlen(h), "text/html", "http://a.b/c/d?e"); }
static char *all(const bz_page *p) { return p->text ? strndup(p->text, p->ntext) : strdup(""); }
static int unit(void)
{
	static const char *const r[][3] = {
		{ "http://a.b/c/d?e", "x", "http://a.b/c/x" }, { "http://a.b/c/d?e", "/x", "http://a.b/x" }, { "http://a.b/c/d?e", "../../x", "http://a.b/x" }, { "http://a.b/c/d?e", "?q", "http://a.b/c/d?q" },
		{ "https://a.b", "x", "https://a.b/x" }, { "https://a.b/", "//C.d/E", "https://c.d/E" }, { "https://a.b/", "javascript:alert(1)", NULL }, { "https://a.b/", "mailto:a@b", NULL }, { "https://a.b/", "#x", NULL },
		{ "https://a.b/", " y z\r\nHost: evil#f ", "https://a.b/y%20zHost:%20evil" }, { "https://a.b/", "http://u:p@c.d/", NULL }, { NULL, "x", NULL }, { "https://a.b/c/", "./d/./e/..", "https://a.b/c/d/" },
		{ "https://a.b/", "https://c.d?x=http://e/f", "https://c.d/?x=http://e/f" }, { "https://a.b/", "file:///etc/passwd", NULL }, { "https://a.b/", "http://c.d:80/\xc3\xa9", "http://c.d:80/%C3%A9" }, { "https://a.b/", "http:///x", NULL } };
	for (unsigned i = 0; i < sizeof(r) / sizeof(*r); i++) same(r[i][1], bz_resolve(r[i][0], r[i][1]), r[i][2]);
	same("typed", bz_from_typed("example.com"), "https://example.com/"); same("typed", bz_from_typed(" http://x.y/z "), "http://x.y/z");
	same("typed", bz_from_typed("what is 3.5 & more"), "https://html.duckduckgo.com/html/?q=what+is+3.5+%26+more"); same("typed", bz_from_typed("cats"), "https://html.duckduckgo.com/html/?q=cats"); same("typed", bz_from_typed("  "), NULL);
	yes("video", bz_is_video("http://a/b.MP4?x")); yes("not video", !bz_is_video("http://a/b?x=.mp4")); yes("not video", !bz_is_video("http://a.mp4/"));
	bz_page *p = P("<title> T &amp; U </title><p>One  <b>two</b> <a href=x>three</a>&nbsp;f&#111;ur<script>no<p></script><style>p{}</style><p>f&uuml;nf &lt;b&gt;");
	same("title", strdup(p->title), "T & U "); same("text", all(p), "One two three\xc2\xa0" "fourf\xc3\xbcnf <b>"); yes("items", p->nitem == 2); yes("link", p->link.n == 1); bz_page_free(p);
	p = P("<div hidden>a<div>b</div>c</div>d<ul><li><li>e</ul>1 < 2<!-- <p>x --> <pre>\na\n b</pre>");
	yes("an empty point is left out", p->nitem == 4); same("hidden, lists, pre", all(p), "d\xe2\x80\xa2 \xe2\x80\xa2 e1 < 2a\n b"); bz_page_free(p);
	p = bz_parse("caf\xe9 \x93q\x94", 8, "text/html; charset=ISO-8859-1", "http://a.b/"); same("latin", all(p), "caf\xc3\xa9 \xe2\x80\x9cq\xe2\x80\x9d"); bz_page_free(p);
	p = P("a\xff\xc3(\xed\xa0"); same("broken utf-8", all(p), "a\xef\xbf\xbd\xef\xbf\xbd(\xef\xbf\xbd\xef\xbf\xbd"); bz_page_free(p);
	p = P("<video src=/v.mp4></video><script>{\"u\":\"https:\\/\\/c.d\\/e.m3u8?a=1\\u0026b=2\"}</script><meta property=og:video content='http://x.y/z.mp4'><a href=/w.mov>w</a><source src=/v.mp4>");
	yes("videos", p->video.n == 4 && p->item[3].type == BZ_VIDEO); same("video in a script", strdup(p->video.v[1]), "https://c.d/e.m3u8?a=1&b=2"); bz_page_free(p);
	p = P("<form action=/s><input type=hidden name=l value='a b'><input name=q><input type=submit></form><form method=post><input name=x></form>");
	yes("form", p->nform == 1 && !strcmp(p->form[0].name, "q") && !strcmp(p->form[0].hidden, "l=a+b&") && !strcmp(p->form[0].action, "http://a.b/s")); bz_page_free(p);
	p = P("<a href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fx.y%2Fz%3Fa%3D1&amp;rut=1\">r</a>"); same("search result", strdup(p->link.v[0]), "https://x.y/z?a=1"); bz_page_free(p);
	p = P("<meta http-equiv=refresh content=\"0; url='/n'\">"); same("refresh", strdup(p->refresh), "http://a.b/n"); bz_page_free(p);
	/* rubbish must not break anything (run this with the address sanitizer) */
	static const char *const bits[] = { "<a href=", "<", ">", "\"", "'", "<li>", "</ul>", "<ul>", "<b>", "&#x", "&amp", ";", "<!--", "-->", "<script>", "http://x/a.mp4", "\\u0026", "<img src=a ", "width=99999999", "\xe2\x80", "\xff", " ", "<pre>", "\n", "<form>", "<input name=q>", "<svg/>", "<svg>", "<title>", "=", "/", "hidden", "<br>", "word", "<meta property=og:video content=", "srcset=,", "<base href=//>" };
	srand(1);
	for (int i = 0; i < 40000; i++) {
		char b[2048]; size_t n = 0;
		for (int k = rand() % 40; k > 0; k--) { const char *s = bits[rand() % (sizeof(bits) / sizeof(*bits))]; memcpy(b + n, s, strlen(s)); n += strlen(s); }
		char *exact = malloc(n ? n : 1); memcpy(exact, b, n);
		bz_page *q = bz_parse(exact, n, "text/html", "http://a.b/");
		for (int k = 0; k < q->nitem; k++) if (q->item[k].r0 + q->item[k].nr > (uint32_t)q->nrun) failed++;
		bz_page_free(q); free(exact);
	}
	char *big = malloc(4 << 20); for (int i = 0; i < 4 << 20; i++) big[i] = "<p>ab "[i % 6];
	p = bz_parse(big, 4 << 20, "text/html", "http://a.b/"); yes("a long page is cut", p->cut && p->nitem <= 6000); bz_page_free(p); free(big);
	printf("%d passed, %d failed\n", passed, failed);
	return !!failed;
}
int main(int c, char **v)
{
	if (c > 1 && !strcmp(v[1], "unit")) return unit();
	if (c > 2 && !strcmp(v[1], "get")) {
		bz_reply r; bz_ca_file = c > 3 ? v[3] : NULL;
		for (int i = 0; i < 2; i++) { int e = bz_get(v[2], 1 << 20, NULL, NULL, &r); printf("%d %d %zu %s %s %s\n", e, r.status, r.len, r.type, r.url ? r.url : "-", r.err ? r.err : ""); if (i && !e && r.len < 200) puts(r.body); bz_reply_free(&r); }
		return 0;
	}
	if (c > 2 && !strcmp(v[1], "page")) { static char b[4 << 20]; FILE *f = fopen(v[2], "r"); size_t n = fread(b, 1, sizeof(b), f); bz_page *p = bz_parse(b, n, "text/html; charset=utf-8", "http://a.b/"); dump(p); bz_page_free(p); return 0; }
	if (c > 1 && !strcmp(v[1], "find")) { bz_tv t[8]; int n = bz_air_find(t, 8, 1500); for (int i = 0; i < n; i++) printf("%s|%s|%s:%d|%llx|%x\n", t[i].name, t[i].id, t[i].ip, t[i].port, (unsigned long long)t[i].features, t[i].flags); return 0; }
	if (c > 8 && !strcmp(v[1], "cast")) {
		bz_tv t = { .name = "Test", .id = "test", .port = atoi(v[3]), .features = strtoull(v[4], NULL, 16), .flags = strtoul(v[5], NULL, 16) };
		int last = -1, played = 0;
		snprintf(t.ip, sizeof(t.ip), "%s", v[2]); bz_air_conf(v[7]);
		bz_air_play(&t, v[8]);
		for (int i = 0; i < 400; i++, usleep(50000)) {
			bz_air_now a = bz_air_state();
			if (a.state != last) { printf("%s %s %.1f/%.1f\n", (const char *[]){ "idle", "working", "pin", "playing", "paused", "ended", "failed" }[a.state], a.text, a.at, a.length); fflush(stdout); last = a.state; if (a.state == BZ_AIR_PIN) bz_air_pin(v[6]); if (a.state == BZ_AIR_PAUSED) bz_air_pause(0); }
			if (a.state == BZ_AIR_PLAYING && ++played == 10) bz_air_pause(1);
			if (played > 60 && !strstr(v[8], "short.mp4")) { bz_air_stop(); usleep(500000); puts("stopped"); return 0; }
			if (a.state >= BZ_AIR_ENDED) return a.state == BZ_AIR_FAILED;
		}
		return 1;
	}
	return 2;
}
