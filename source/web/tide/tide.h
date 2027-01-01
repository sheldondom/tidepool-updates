/* SPDX-License-Identifier: MIT */
/* What Tidepool (ui/tv_web.c) and its web engine (web/tide/main.c) say to each other. Kept the same in both folders.
   Socket (fd 3): lines. To the engine:
     size W H | view X Y | open URL (a fresh history) | go URL | back | reload | stop | tap X Y | text T (fills the field in use) | enter (sends its form) | pick N | scripts 0/1
   From it:
     url U | title T | extent W H | scroll X Y | busy 0/1 | back 0/1 | safe N (0 fine, 1 let in without a good certificate) | draw (pictures changed)
     field KIND ALONE VALUE (KIND: text, password, area; ALONE: 1 if it is the only one of its form) | nofield
     select NAME, then option CHOSEN TEXT for each, then choose | video URL | cannot TYPE | source N (the page's text is in shm after the tiles)
   Shared memory (fd 4): struct tide_shm. */
#ifndef TIDE_H
#define TIDE_H
#include <stdint.h>
#define TIDE_W 320
#define TIDE_H_ 128
#define TIDE_TILES 24
#define TIDE_SOURCE (1 << 20)
struct tide_shm {
	struct { volatile int32_t col, row; } at[TIDE_TILES];           /* row < 0: nothing in it */
	uint32_t pix[TIDE_TILES][TIDE_W * TIDE_H_];                     /* blue, green, red, unused */
	char source[TIDE_SOURCE];
};
#endif
