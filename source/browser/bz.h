/* Tidepool's TV browser: tiles, simple web pages, and "Send to TV" (AirPlay). Made for LVGL 9.2, Mbed TLS 3.6 and TweetNaCl.
   Tidepool calls bz_open(); everything else here is shared between the browser's own files. */
#ifndef BZ_H
#define BZ_H
#include <stddef.h>
#include <stdint.h>

/* ---- bz_net.c: addresses and downloads ---- */
char *bz_resolve(const char *base, const char *ref);    /* the full http(s) address of a link on page base (or NULL); NULL if it is not one. free() it */
char *bz_quote(const char *s);                          /* for a query: a b -> a+b. free() it */
char *bz_from_typed(const char *typed);                 /* what was typed: an address, or words to search for. free() it */
int bz_is_video(const char *url);                       /* by its name: .mp4 .m4v .mov .m3u8 */
typedef struct { char *body; size_t len; int status; char type[128]; char *url; const char *err; } bz_reply;
typedef int (*bz_stop)(void *);                         /* asked now and then; not 0: give up */
extern const char *bz_ca_file;                          /* test: use these certificates and not the built-in ones */
int bz_get(const char *url, size_t max, bz_stop stop, void *arg, bz_reply *r);  /* one thread only. 0: r->body is there. Follows redirects; r->url is where it ended */
void bz_reply_free(bz_reply *r);
int bz_random(void *ctx, unsigned char *p, size_t n);
int bz_dial(const char *host, int port, int ms, bz_stop stop, void *arg);       /* a connected non-blocking socket or -1 */

/* ---- bz_html.c: a page as a flat list of things to draw ---- */
enum { BZ_TEXT, BZ_IMG, BZ_RULE, BZ_VIDEO, BZ_INPUT };
enum { BZ_BOLD = 1, BZ_HEAD = 2, BZ_PRE = 4 };
typedef struct { uint32_t off, len; int32_t link; uint8_t style; } bz_run;      /* a piece of text[] */
typedef struct { uint8_t type, indent, gap; uint32_t r0, nr; int32_t ref, w, h; } bz_item;     /* ref: into img, video or form; w, h: as the page says, or 0 */
typedef struct { char *action, *hidden, *name; } bz_form;
typedef struct { char **v; int n, cap; } bz_list;
typedef struct {
	char *url, *title, *refresh;
	char *text; uint32_t ntext, captext;
	bz_run *run; int nrun, caprun;
	bz_item *item; int nitem, capitem;
	bz_list link, img, video;
	bz_form *form; int nform, capform;
	int cut;                                        /* the page was longer than what is shown */
} bz_page;
bz_page *bz_parse(const char *html, size_t len, const char *type, const char *url);
bz_page *bz_message(const char *url, const char *title, const char *text);      /* a page that says something */
bz_page *bz_video_page(const char *url);
void bz_page_free(bz_page *p);

/* ---- bz_air.c: AirPlay ---- */
typedef struct { char name[64], id[64], ip[48]; int port; uint64_t features; unsigned flags; } bz_tv;
enum { BZ_AIR_IDLE, BZ_AIR_WORKING, BZ_AIR_PIN, BZ_AIR_PLAYING, BZ_AIR_PAUSED, BZ_AIR_ENDED, BZ_AIR_FAILED };
typedef struct { int state; char tv[64], text[96]; double at, length; } bz_air_now;
void bz_air_conf(const char *file);                     /* where pairings are kept */
int bz_air_find(bz_tv *tv, int max, int ms);            /* looks on the network for that long; how many were found */
int bz_air_play(const bz_tv *tv, const char *url);      /* starts it on its own thread; anything playing is stopped */
void bz_air_pin(const char *pin);                       /* answer to BZ_AIR_PIN; NULL: cancel */
void bz_air_pause(int on);
void bz_air_stop(void);
bz_air_now bz_air_state(void);

/* ---- bz_ui.c: for those who included lvgl.h before ---- */
#ifdef LVGL_H
typedef struct {
	const lv_font_t *body, *bold, *head, *small;    /* NULL: LVGL's default */
	const char *dir;                                /* where pinned pages and pairings are kept; NULL: nowhere */
	void (*closed)(void);                           /* "Exit" was tapped; the browser is gone already */
} bz_config;
lv_obj_t *bz_open(lv_obj_t *parent, const bz_config *c);
void bz_close(void);                                    /* a video on the TV goes on */
#endif
#endif
