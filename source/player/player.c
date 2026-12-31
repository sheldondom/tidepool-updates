/* n72-player FILE : plays one song on the iPod's sound chip and ends. FFmpeg decodes; the sound goes straight to the kernel (ALSA ioctls).
   Commands arrive on the abstract socket "@n72-player": "pause", "play". TP_LENGTH: a file to write the song's length to, in seconds.
   TP_RAW: write the samples to this file instead of playing them (tests). Exit 0: played to the end, 1: could not be played. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <sound/asound.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>

#define HIST 16384                      /* frames; at least the sound buffer, so that a pause loses nothing */
static int pcm = -1, raw = -1, ctl = -1;
static unsigned buffer, period;
static int16_t hist[HIST][2];
static unsigned long long fed;          /* frames given to the sound chip so far */

static void any(struct snd_pcm_hw_params *p)
{
	memset(p, 0, sizeof(*p));
	for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK; i++) memset(p->masks[i].bits, 0xff, sizeof(p->masks[i].bits));
	for (int i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; i++) p->intervals[i].max = UINT_MAX;
	p->rmask = ~0u; p->info = ~0u;
}
static void only(struct snd_pcm_hw_params *p, int what, unsigned v)
{
	struct snd_mask *m = &p->masks[what - SNDRV_PCM_HW_PARAM_FIRST_MASK];
	memset(m->bits, 0, sizeof(m->bits)); m->bits[v / 32] = 1u << v % 32;
}
static void range(struct snd_pcm_hw_params *p, int what, unsigned a, unsigned b)
{
	struct snd_interval *i = &p->intervals[what - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
	i->min = a; i->max = b; i->integer = 1;
}
static void want(struct snd_pcm_hw_params *p, unsigned rate, int sizes)
{
	any(p);
	only(p, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	only(p, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	range(p, SNDRV_PCM_HW_PARAM_CHANNELS, 2, 2);
	range(p, SNDRV_PCM_HW_PARAM_RATE, rate, rate);
	if (sizes) range(p, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, 1024, 4096);
	range(p, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, 256, HIST);
}
/* Opens the sound chip at the song's own rate if it can do that, otherwise at 44100 or 48000. Returns the rate, 0 if there is no sound. */
static unsigned sound_open(unsigned rate)
{
	unsigned try[3] = { rate, 44100, 48000 };
	struct snd_pcm_hw_params h;
	struct snd_pcm_sw_params s = { 0 };
	for (int i = 0; i < 20 && pcm < 0; i++) {       /* the previous song may still be letting go of it */
		pcm = open("/dev/snd/pcmC0D0p", O_RDWR | O_CLOEXEC | O_NONBLOCK);
		if (pcm < 0 && errno != EBUSY && errno != EAGAIN) return 0;
		if (pcm < 0) usleep(50000);
	}
	if (pcm < 0) return 0;
	fcntl(pcm, F_SETFL, fcntl(pcm, F_GETFL) & ~O_NONBLOCK);
	for (int i = 0; i < 6; i++) {
		want(&h, try[i % 3], i < 3);
		if (ioctl(pcm, SNDRV_PCM_IOCTL_HW_PARAMS, &h)) continue;
		period = h.intervals[SNDRV_PCM_HW_PARAM_PERIOD_SIZE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
		buffer = h.intervals[SNDRV_PCM_HW_PARAM_BUFFER_SIZE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL].min;
		s.period_step = 1; s.avail_min = period; s.start_threshold = buffer - period; s.stop_threshold = buffer;
		for (s.boundary = buffer; s.boundary * 2 <= (unsigned long)LONG_MAX - buffer; ) s.boundary *= 2;
		if (ioctl(pcm, SNDRV_PCM_IOCTL_SW_PARAMS, &s) || ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE)) continue;
		return try[i % 3];
	}
	return 0;
}
static int put(const int16_t (*b)[2], unsigned n)
{
	if (raw >= 0) return write(raw, b, n * 4) == (ssize_t)(n * 4) ? 0 : -1;
	for (int bad = 0; n; ) {
		struct snd_xferi x = { .buf = (void *)b, .frames = n };
		if (ioctl(pcm, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x)) {
			if (errno == EINTR) continue;
			if (++bad > 20 || ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE)) return -1;       /* too late with the sound: go on from here */
			if (getenv("TP_VERBOSE")) printf("late at %llu\n", fed);
			continue;
		}
		bad = 0; b += x.result; n -= x.result;
	}
	return 0;
}
/* On "pause" the sound stops at once; "play" goes on with the part that had not been heard yet. */
static int commands(void)
{
	char c[16];
	ssize_t n;
	int r = 0;
	while (ctl >= 0 && (n = recv(ctl, c, sizeof(c) - 1, MSG_DONTWAIT)) > 0) {
		c[n] = 0;
		if (strcmp(c, "pause")) continue;
		snd_pcm_sframes_t left = 0;
		if (pcm >= 0 && ioctl(pcm, SNDRV_PCM_IOCTL_DELAY, &left)) left = 0;
		if (left < 0) left = 0;
		if (left > HIST) left = HIST;
		if ((unsigned long long)left > fed) left = fed;
		if (pcm >= 0) ioctl(pcm, SNDRV_PCM_IOCTL_DROP);
		do { n = recv(ctl, c, sizeof(c) - 1, 0); if (n < 0 && errno != EINTR) return -1; c[n > 0 ? n : 0] = 0; } while (strcmp(c, "play"));
		if (pcm >= 0 && ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE)) return -1;
		for (unsigned long long i = fed - left; !r && i < fed; ) {
			unsigned at = i % HIST, k = HIST - at;
			if (k > fed - i) k = fed - i;
			r = put((const int16_t (*)[2])hist + at, k); i += k;
		}
	}
	return r;
}
static int play(const int16_t (*b)[2], unsigned n)
{
	while (n) {
		unsigned at = fed % HIST, k = n < 1024 ? n : 1024;
		if (k > HIST - at) k = HIST - at;
		if (commands()) return -1;
		memcpy(hist[at], b, k * 4);
		if (put(b, k)) return -1;
		fed += k; b += k; n -= k;
	}
	return 0;
}
static void finish(void)
{
	static const int16_t quiet[1024][2];
	snd_pcm_sframes_t left;
	if (pcm < 0) return;
	unsigned long long end = fed;
	for (unsigned i = 0; i < period * 2; i += 1024) if (play(quiet, 1024)) return;
	ioctl(pcm, SNDRV_PCM_IOCTL_START);              /* a song shorter than the buffer has not started yet */
	while (!commands() && !ioctl(pcm, SNDRV_PCM_IOCTL_DELAY, &left) && left > (snd_pcm_sframes_t)(fed - end)) usleep(20000);
	ioctl(pcm, SNDRV_PCM_IOCTL_DROP);
}
int main(int argc, char **argv)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	AVFormatContext *f = NULL;
	AVCodecContext *d;
	const AVCodec *codec;
	SwrContext *sw = NULL;
	AVPacket *pk = av_packet_alloc();
	AVFrame *fr = av_frame_alloc();
	const char *lf = getenv("TP_LENGTH"), *rf = getenv("TP_RAW");
	static int16_t out[8192][2];
	unsigned rate;
	int st, bad = 0, frames = 0, fd;
	/* started without open files: anything printed must not end up in the sound */
	do fd = open("/dev/null", O_RDWR); while (fd >= 0 && fd <= 2);
	if (fd > 2) close(fd);
	av_log_set_level(getenv("TP_VERBOSE") ? AV_LOG_WARNING : AV_LOG_QUIET);
	if (argc != 2 || !pk || !fr) return 1;
	setpriority(PRIO_PROCESS, 0, -10);
	ctl = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	memcpy(a.sun_path + 1, "n72-player", 10);
	for (int i = 0; i < 20 && bind(ctl, (struct sockaddr *)&a, offsetof(struct sockaddr_un, sun_path) + 11); i++) usleep(50000);
	char url[4096];
	snprintf(url, sizeof(url), "file:%s", argv[1]); /* so that no name is taken for another protocol */
	if (avformat_open_input(&f, url, NULL, NULL) || avformat_find_stream_info(f, NULL) < 0) return 1;
	st = av_find_best_stream(f, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
	if (st < 0 || !codec) return 1;
	for (unsigned i = 0; i < f->nb_streams; i++) if ((int)i != st) f->streams[i]->discard = AVDISCARD_ALL;
	d = avcodec_alloc_context3(codec);
	if (!d || avcodec_parameters_to_context(d, f->streams[st]->codecpar) < 0 || avcodec_open2(d, codec, NULL) || d->sample_rate <= 0) return 1;
	if (lf && f->duration > 0) {
		FILE *l = fopen(lf, "w");
		if (l) { fprintf(l, "%.1f\n", (double)f->duration / AV_TIME_BASE); fclose(l); }
	}
	if (rf) { raw = open(rf, O_WRONLY | O_CREAT | O_TRUNC, 0644); rate = 44100; if (raw < 0) return 1; }
	else if (!(rate = sound_open(d->sample_rate))) return 1;
	if (getenv("TP_VERBOSE")) { printf("%s %d Hz %d ch, sound %u Hz, buffer %u, period %u\n", codec->name, d->sample_rate, d->ch_layout.nb_channels, rate, buffer, period); fflush(stdout); }
	for (int end = 0, in_rate = 0, in_fmt = -1; ; ) {
		int r = avcodec_receive_frame(d, fr);
		if (r == AVERROR(EAGAIN)) {
			if (end) break;
			r = av_read_frame(f, pk);
			if (r < 0) { end = 1; avcodec_send_packet(d, NULL); continue; }
			if (pk->stream_index == st && avcodec_send_packet(d, pk) < 0 && ++bad > 200 && !frames) return 1;      /* a damaged part is skipped */
			av_packet_unref(pk);
			continue;
		}
		if (r == AVERROR_EOF) break;
		if (r < 0) { if (++bad > 200) break; continue; }
		static AVChannelLayout in_ch;
		if (!sw || fr->sample_rate != in_rate || fr->format != in_fmt || av_channel_layout_compare(&fr->ch_layout, &in_ch)) {
			AVChannelLayout two = AV_CHANNEL_LAYOUT_STEREO;
			swr_free(&sw);
			in_rate = fr->sample_rate; in_fmt = fr->format; av_channel_layout_copy(&in_ch, &fr->ch_layout);
			if (fr->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&fr->ch_layout, fr->ch_layout.nb_channels);
			if (swr_alloc_set_opts2(&sw, &two, AV_SAMPLE_FMT_S16, rate, &fr->ch_layout, fr->format, fr->sample_rate, 0, NULL) < 0 || swr_init(sw) < 0) return 1;
		}
		uint8_t *o[1] = { (uint8_t *)out };
		int n = swr_convert(sw, o, 8192, (const uint8_t **)fr->extended_data, fr->nb_samples);
		while (n > 0) { if (play((const int16_t (*)[2])out, n)) return 1; n = swr_convert(sw, o, 8192, NULL, 0); }
		frames++;
		av_frame_unref(fr);
	}
	if (!frames) return 1;
	finish();
	return 0;
}
