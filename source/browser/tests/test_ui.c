/* The browser on a screen in memory, 320x480 like the iPod's. Reads a script:  tap X Y | drag X Y X2 Y2 | wait MS | shot FILE.ppm | type TEXT | close | open     test_ui DIR [CA.pem] [WIDTH HEIGHT] < script */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "lvgl.h"
#include "../bz.h"
static int W = 320, H = 480, px, py, down;
static uint16_t *fb; static char *dir;
static uint32_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { for (int y = a->y1; y <= a->y2; y++, p += lv_area_get_width(a) * 2) memcpy(fb + y * W + a->x1, p, lv_area_get_width(a) * 2); lv_display_flush_ready(d); }
static void touch(lv_indev_t *i, lv_indev_data_t *d) { (void)i; d->point.x = px; d->point.y = py; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void run(uint32_t n) { for (uint32_t t = ms(); ms() - t < n; usleep(3000)) lv_timer_handler(); }
static void closed(void) { puts("closed"); }
static void start(void) { bz_open(lv_screen_active(), &(bz_config){ .body = &lv_font_montserrat_14, .bold = &lv_font_montserrat_16, .head = &lv_font_montserrat_20, .small = &lv_font_montserrat_12, .dir = dir, .closed = closed }); }
static lv_obj_t *writing(lv_obj_t *o) { if (lv_obj_check_type(o, &lv_textarea_class)) return o; for (int i = lv_obj_get_child_count(o) - 1; i >= 0; i--) { lv_obj_t *r = writing(lv_obj_get_child(o, i)); if (r) return r; } return NULL; }
int main(int c, char **v)
{
	char l[600]; static uint8_t buf[640 * 60 * 2] __attribute__((aligned(16)));
	dir = v[1]; if (c > 2 && *v[2]) bz_ca_file = v[2];
	if (c > 4) { W = atoi(v[3]); H = atoi(v[4]); }
	fb = calloc(W * H, 2);
	lv_init(); lv_tick_set_cb(ms);
	lv_display_t *d = lv_display_create(W, H); lv_display_set_flush_cb(d, flush); lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, touch);
	start(); run(200);
	while (fgets(l, sizeof(l), stdin)) {
		int a, b, x, y; char s[500]; l[strcspn(l, "\n")] = 0;
		if (sscanf(l, "tap %d %d", &a, &b) == 2) { px = a; py = b; down = 1; run(80); down = 0; run(150); }
		else if (sscanf(l, "drag %d %d %d %d", &a, &b, &x, &y) == 4) { down = 1; for (int i = 0; i <= 12; i++) { px = a + (x - a) * i / 12; py = b + (y - b) * i / 12; run(20); } down = 0; run(700); }
		else if (sscanf(l, "wait %d", &a) == 1) run(a);
		else if (sscanf(l, "shot %499s", s) == 1) { lv_refr_now(NULL); FILE *f = fopen(s, "w"); fprintf(f, "P6 %d %d 255\n", W, H); for (int i = 0; i < W * H; i++) { fputc(fb[i] >> 11 << 3, f); fputc((fb[i] >> 5 & 63) << 2, f); fputc((fb[i] & 31) << 3, f); } fclose(f); }
		else if (sscanf(l, "type %499[^\n]", s) == 1) { lv_obj_t *t = writing(lv_screen_active()); if (!t) { puts("nothing to type in"); return 1; } lv_textarea_set_text(t, s); lv_obj_send_event(t, LV_EVENT_READY, NULL); run(150); }
		else if (!strcmp(l, "close")) { bz_close(); run(100); } else if (!strcmp(l, "open")) { start(); run(200); }
	}
	bz_close(); run(100); printf("done, %d objects left\n", (int)lv_obj_get_child_count(lv_screen_active()));
	return 0;
}
