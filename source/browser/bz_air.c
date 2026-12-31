/* "Send to TV": finds AirPlay receivers, pairs with them (the TV shows a PIN once) and has them play the address of a video.
   The TV fetches the video by itself; the iPod only holds the line open. The protocol is as pyatv (MIT, Pierre Stahl) describes it. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <mbedtls/bignum.h>
#include <mbedtls/chachapoly.h>
#include <mbedtls/md.h>
#include <mbedtls/sha512.h>
#include "bz.h"
#include "tweetnacl.h"

typedef unsigned char u8;
#define F_MEDIA_CONTROL (1ull << 38)
#define F_SYSTEM_PAIRING (1ull << 43)
#define F_CORE_PAIRING (1ull << 48)
#define SF_PIN (0x8 | 0x200)

/* TweetNaCl wants this from the program that uses it; Tidepool's own is used if it has one. */
__attribute__((weak)) void randombytes(u8 *p, unsigned long long n) { if (bz_random(NULL, p, n)) abort(); }

static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }

/* ---- what the screen sees, and what it asks for ---- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER, turn = PTHREAD_MUTEX_INITIALIZER;
static bz_air_now S;
static char pin[16], conf_file[256];
static int pin_given, want_pause;
static volatile unsigned serial;        /* a new one ends the thread before */
void bz_air_conf(const char *f) { snprintf(conf_file, sizeof(conf_file), "%s", f); }
bz_air_now bz_air_state(void) { pthread_mutex_lock(&mu); bz_air_now s = S; pthread_mutex_unlock(&mu); return s; }
void bz_air_pin(const char *p) { pthread_mutex_lock(&mu); snprintf(pin, sizeof(pin), "%s", p ? p : ""); pin_given = 1; pthread_mutex_unlock(&mu); }
void bz_air_pause(int on) { pthread_mutex_lock(&mu); want_pause = on; pthread_mutex_unlock(&mu); }
void bz_air_stop(void) { pthread_mutex_lock(&mu); serial++; S.state = BZ_AIR_IDLE; S.text[0] = 0; pthread_mutex_unlock(&mu); }

/* ---- small pieces of cryptography ---- */
static void hmac(const void *k, size_t kn, const void *d, size_t n, u8 o[64]) { mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA512), k, kn, d, n, o); }
static void hkdf(const char *salt, const char *info, const u8 *secret, size_t n, u8 o[32])
{
	u8 prk[64], t[64], in[80];
	size_t k = strlen(info);
	hmac(salt, strlen(salt), secret, n, prk);
	memcpy(in, info, k); in[k] = 1;
	hmac(prk, 64, in, k + 1, t); memcpy(o, t, 32);
}
static int seal(const u8 key[32], const u8 nonce[12], const u8 *aad, size_t an, const u8 *in, size_t n, u8 *out)       /* out: n + 16 */
{
	mbedtls_chachapoly_context c;
	mbedtls_chachapoly_init(&c);
	int r = mbedtls_chachapoly_setkey(&c, key) || mbedtls_chachapoly_encrypt_and_tag(&c, n, nonce, aad, an, in, out, out + n);
	mbedtls_chachapoly_free(&c);
	return r;
}
static int unseal(const u8 key[32], const u8 nonce[12], const u8 *aad, size_t an, const u8 *in, size_t n, u8 *out)     /* in: n + 16 */
{
	mbedtls_chachapoly_context c;
	mbedtls_chachapoly_init(&c);
	int r = mbedtls_chachapoly_setkey(&c, key) || mbedtls_chachapoly_auth_decrypt(&c, n, nonce, aad, an, in + n, in, out);
	mbedtls_chachapoly_free(&c);
	return r;
}
static void name_nonce(const char *s, u8 n[12]) { memset(n, 0, 4); memcpy(n + 4, s, 8); }
static void sign(const u8 sk[64], const u8 *m, size_t n, u8 sig[64]) { u8 sm[256]; unsigned long long k; crypto_sign(sm, &k, m, n, sk); memcpy(sig, sm, 64); }
static int signed_by(const u8 pk[32], const u8 *m, size_t n, const u8 *sig)
{
	u8 sm[256], o[256]; unsigned long long k;
	if (n + 64 > sizeof(sm)) return 0;
	memcpy(sm, sig, 64); memcpy(sm + 64, m, n);
	return crypto_sign_open(o, &k, sm, n + 64, pk) == 0;
}

/* ---- TLV8 ---- */
enum { T_METHOD = 0, T_ID = 1, T_SALT = 2, T_KEY = 3, T_PROOF = 4, T_DATA = 5, T_SEQ = 6, T_ERROR = 7, T_SIGNATURE = 10, T_FLAGS = 19 };
static size_t tlv_put(u8 *o, int tag, const void *v, size_t n)
{
	const u8 *p = v; u8 *q = o;
	while (n) { size_t k = n > 255 ? 255 : n; *q++ = tag; *q++ = k; memcpy(q, p, k); q += k; p += k; n -= k; }
	return q - o;
}
static size_t tlv_get(const u8 *d, size_t n, int tag, u8 *o, size_t max)        /* its length; 0: not there, or too long */
{
	size_t got = 0;
	for (size_t i = 0; i + 2 <= n && i + 2 + d[i + 1] <= n; i += 2 + d[i + 1]) if (d[i] == tag) {
		if (got + d[i + 1] > max) return 0;
		memcpy(o + got, d + i + 2, d[i + 1]); got += d[i + 1];
	}
	return got;
}

/* ---- the line to the TV ---- */
typedef struct { u8 out[32], in[32]; uint64_t no, ni; int on; u8 raw[1100]; size_t nraw; } cipher;
typedef struct { int fd, ev, udp, cseq; unsigned me; cipher c, e; char ip[48], self[48], *buf; size_t n; char evbuf[4096]; size_t nev; uint32_t session; char dacp[20]; u8 shared[64]; size_t nshared; } air;
static int over(void *a) { return ((air *)a)->me != serial; }
static void counter(uint64_t v, u8 n[12]) { memset(n, 0, 12); for (int i = 0; i < 8; i++) n[4 + i] = v >> 8 * i; }
static int send_all(air *a, int fd, const u8 *b, size_t n)
{
	long long until = now_ms() + 10000;
	while (n) {
		ssize_t r = send(fd, b, n, MSG_NOSIGNAL);
		if (r > 0) { b += r; n -= r; continue; }
		if (r < 0 && errno == EINTR) continue;
		if (r < 0 && errno != EAGAIN) return -1;
		struct pollfd p = { .fd = fd, .events = POLLOUT };
		if (over(a) || now_ms() > until) return -1;
		poll(&p, 1, 200);
	}
	return 0;
}
static int cipher_send(air *a, int fd, cipher *c, const u8 *b, size_t n)
{
	u8 f[2 + 1024 + 16], nonce[12];
	if (!c->on) return send_all(a, fd, b, n);
	while (n) {
		size_t k = n > 1024 ? 1024 : n;
		f[0] = k; f[1] = k >> 8;
		counter(c->no++, nonce);
		if (seal(c->out, nonce, f, 2, b, k, f + 2) || send_all(a, fd, f, k + 18)) return -1;
		b += k; n -= k;
	}
	return 0;
}
/* what has arrived on fd, in the clear, added to *buf (at most max). -1: the line is dead */
static int cipher_recv(int fd, cipher *c, char *buf, size_t *n, size_t max)
{
	u8 nonce[12];
	for (;;) {
		if (!c->on) {
			if (*n >= max) return -1;
			ssize_t r = recv(fd, buf + *n, max - *n, 0);
			if (r > 0) { *n += r; continue; }
			return r < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
		}
		size_t need = c->nraw < 2 ? 2 : 2 + (c->raw[0] | c->raw[1] << 8) + 16;
		if (need > sizeof(c->raw)) return -1;
		if (c->nraw < need) {
			ssize_t r = recv(fd, c->raw + c->nraw, need - c->nraw, 0);
			if (r > 0) { c->nraw += r; continue; }
			return r < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
		}
		if (need == 2) continue;
		size_t k = need - 18;
		if (*n + k > max) return -1;
		counter(c->ni++, nonce);
		if (unseal(c->in, nonce, c->raw, 2, c->raw + 2, k, (u8 *)buf + *n)) return -1;
		*n += k; c->nraw = 0;
	}
}
static const char *header(const char *b, const char *end, const char *name, char *o, size_t max)
{
	size_t n = strlen(name);
	o[0] = 0;
	for (const char *l = b; l < end && (l = memmem(l, end - l, "\r\n", 2)); ) {
		l += 2;
		if ((size_t)(end - l) > n && !strncasecmp(l, name, n) && l[n] == ':') {
			l += n + 1; while (l < end && *l == ' ') l++;
			const char *e = memmem(l, end - l + 2, "\r\n", 2);
			snprintf(o, max, "%.*s", (int)((e ? e : end) - l), l);
			return o;
		}
	}
	return NULL;
}
/* one whole message at the start of b: its length, or 0. *body, *bn: its body */
static size_t whole(const char *b, size_t n, const char **body, size_t *bn)
{
	char v[32];
	const char *h = memmem(b, n, "\r\n\r\n", 4);
	if (!h) return 0;
	long l = header(b, h, "Content-Length", v, sizeof(v)) ? strtol(v, NULL, 10) : 0;
	if (l < 0 || l > 1 << 20) l = 1 << 20;
	*body = h + 4; *bn = l;
	return (size_t)(h + 4 - b) + l <= n ? (size_t)(h + 4 - b) + l : 0;
}
#define BUF 65536
/* Waits up to ms for something from the TV and deals with the two side lines: events (always answered with OK) and the clock. */
static int pump(air *a, int ms)
{
	struct pollfd p[3] = { { .fd = a->fd, .events = POLLIN }, { .fd = a->ev, .events = POLLIN }, { .fd = a->udp, .events = POLLIN } };
	if (poll(p, 3, ms) <= 0) return 0;
	if (p[2].revents) {
		u8 q[64]; struct sockaddr_storage from; socklen_t fl = sizeof(from);
		ssize_t k = recvfrom(a->udp, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
		if (k >= 32) {
			struct timespec t; clock_gettime(CLOCK_REALTIME, &t);
			uint32_t s = htonl((uint32_t)(t.tv_sec + 2208988800u)), f = htonl((uint32_t)(((uint64_t)t.tv_nsec << 32) / 1000000000u));
			u8 r[32] = { q[0], 0xd3, 0, 7 };
			memcpy(r + 8, q + 24, 8); memcpy(r + 16, &s, 4); memcpy(r + 20, &f, 4); memcpy(r + 24, &s, 4); memcpy(r + 28, &f, 4);
			sendto(a->udp, r, 32, 0, (struct sockaddr *)&from, fl);
		}
	}
	if (p[1].revents && a->ev >= 0) {
		const char *b; size_t bn, k; char v[64], o[200];
		int dead = cipher_recv(a->ev, &a->e, a->evbuf, &a->nev, sizeof(a->evbuf));
		while (!dead && (k = whole(a->evbuf, a->nev, &b, &bn))) {
			const char *cs = header(a->evbuf, b - 4, "CSeq", v, sizeof(v));
			int l = snprintf(o, sizeof(o), "RTSP/1.0 200 OK\r\nContent-Length: 0\r\nAudio-Latency: 0\r\n%s%s%s\r\n", cs ? "CSeq: " : "", cs ? cs : "", cs ? "\r\n" : "");
			dead = cipher_send(a, a->ev, &a->e, (u8 *)o, l);
			memmove(a->evbuf, a->evbuf + k, a->nev - k); a->nev -= k;
		}
		if (dead) { close(a->ev); a->ev = -1; }
	}
	if (p[0].revents) return cipher_recv(a->fd, &a->c, a->buf, &a->n, BUF);
	return 0;
}
/* One question and its answer. The status, or -1. The body goes to o (0 at its end), *on: its size. */
static int ask(air *a, const char *method, const char *uri, int rtsp, const char *extra, const void *body, size_t n, char *o, size_t max, size_t *on)
{
	char h[1200], from[100];
	const char *b; size_t bn, k;
	long long until = now_ms() + 15000;
	if (!uri) { snprintf(from, sizeof(from), "rtsp://%s/%u", a->self, a->session); uri = from; }
	int l = snprintf(h, sizeof(h), "%s %s %s\r\n%s", method, uri, rtsp ? "RTSP/1.0" : "HTTP/1.1", extra ? extra : "");
	if (rtsp) l += snprintf(h + l, sizeof(h) - l, "User-Agent: AirPlay/550.10\r\nCSeq: %d\r\nDACP-ID: %s\r\nActive-Remote: %u\r\nClient-Instance: %s\r\n", a->cseq++, a->dacp, a->session, a->dacp);
	l += snprintf(h + l, sizeof(h) - l, "Content-Length: %zu\r\n\r\n", n);
	if (l >= (int)sizeof(h)) return -1;
	char *all = malloc(l + n);
	if (!all) return -1;
	memcpy(all, h, l); if (n) memcpy(all + l, body, n);
	int bad = cipher_send(a, a->fd, &a->c, (u8 *)all, l + n);
	free(all);
	if (bad) return -1;
	while (!(k = whole(a->buf, a->n, &b, &bn))) {
		if (over(a) || now_ms() > until) return -1;
		if (pump(a, 200) && !whole(a->buf, a->n, &b, &bn)) return -1;
	}
	int status = a->n > 12 ? atoi(a->buf + 9) : -1;
	if (o && max) { size_t c = bn < max - 1 ? bn : max - 1; memcpy(o, b, c); o[c] = 0; if (on) *on = c; }
	a->n -= k; memmove(a->buf, a->buf + k, a->n);
	return status;
}

/* ---- pairing ---- */
#define HKP(n) "User-Agent: AirPlay/320.20\r\nConnection: keep-alive\r\nX-Apple-HKP: " n "\r\nContent-Type: application/octet-stream\r\n"
typedef struct { char id[64]; u8 sk[64], tvkey[32]; char tvid[80], me[40]; } pairing;
static void hex(const u8 *b, int n, char *o) { for (int i = 0; i < n; i++) sprintf(o + 2 * i, "%02x", b[i]); }
static int unhex(const char *s, u8 *b, int n) { for (int i = 0; i < n; i++) { unsigned x; if (sscanf(s + 2 * i, "%2x", &x) != 1) return -1; b[i] = x; } return s[2 * n] ? -1 : 0; }
static int load(const char *id, pairing *p)
{
	char l[512], s[134], k[70];
	FILE *f = conf_file[0] ? fopen(conf_file, "r") : NULL;
	int ok = 0;
	while (f && !ok && fgets(l, sizeof(l), f))
		ok = sscanf(l, "%63s %133s %69s %39s %79s", p->id, s, k, p->me, p->tvid) == 5 && !strcmp(p->id, id) && !unhex(s, p->sk, 64) && !unhex(k, p->tvkey, 32);
	if (f) fclose(f);
	return ok;
}
static void store(const char *id, const pairing *p)     /* p NULL: forget it */
{
	char t[270], l[512], w[64], s[129], k[65];
	if (!conf_file[0]) return;
	snprintf(t, sizeof(t), "%s.new", conf_file);
	int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	FILE *o = fd >= 0 ? fdopen(fd, "w") : NULL, *f = fopen(conf_file, "r");
	if (!o) { if (f) fclose(f); return; }
	while (f && fgets(l, sizeof(l), f)) if (sscanf(l, "%63s", w) == 1 && strcmp(w, id)) fputs(l, o);
	if (f) fclose(f);
	if (p) { hex(p->sk, 64, s); hex(p->tvkey, 32, k); fprintf(o, "%s %s %s %s %s\n", id, s, k, p->me, p->tvid); }
	int bad = fflush(o) || fsync(fileno(o));
	if (fclose(o) || bad) unlink(t); else rename(t, conf_file);
}
static const char N3072[] = "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245"
	"E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F"
	"83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3BE39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9"
	"DE2BCBF6955817183995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7"
	"ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E208E24FA074E5AB31"
	"43DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";
#define P 384
/* SRP-6a as HomeKit uses it. In: the TV's salt and key, the PIN. Out: our key A, the proof M, the secret K. */
static int srp(const char *code, const u8 salt[16], const u8 *B, size_t bn, u8 A[P], u8 M[64], u8 K[64], u8 tvproof[64])
{
	mbedtls_mpi n, g, a, b, k, u, x, t, e, rr;
	mbedtls_mpi *all[] = { &n, &g, &a, &b, &k, &u, &x, &t, &e, &rr };
	u8 h[64], h2[64], two[P * 2], r[64], s[P], msg[64 + 64 + 16 + P + P + 64];
	char who[40];
	int bad = -1;
	for (int i = 0; i < 10; i++) mbedtls_mpi_init(all[i]);
#define T(f) if (f) goto end
	T(bn > P); T(mbedtls_mpi_read_string(&n, 16, N3072)); T(mbedtls_mpi_lset(&g, 5)); T(mbedtls_mpi_read_binary(&b, B, bn));
	T(mbedtls_mpi_mod_mpi(&t, &b, &n)); T(!mbedtls_mpi_cmp_int(&t, 0));
	do {    /* a key that starts with 0 is written in two ways by different programs: take another one */
		T(bz_random(NULL, r, 32)); T(mbedtls_mpi_read_binary(&a, r, 32)); T(mbedtls_mpi_exp_mod(&t, &g, &a, &n, &rr)); T(mbedtls_mpi_write_binary(&t, A, P));
	} while (!A[0]);
	T(mbedtls_mpi_write_binary(&n, two, P)); memset(two + P, 0, P); two[2 * P - 1] = 5;
	mbedtls_sha512(two, 2 * P, h, 0); T(mbedtls_mpi_read_binary(&k, h, 64));
	memcpy(two, A, P); T(mbedtls_mpi_write_binary(&b, two + P, P));
	mbedtls_sha512(two, 2 * P, h, 0); T(mbedtls_mpi_read_binary(&u, h, 64));
	int l = snprintf(who, sizeof(who), "Pair-Setup:%s", code);
	mbedtls_sha512((u8 *)who, l, h, 0); memcpy(two, salt, 16); memcpy(two + 16, h, 64);
	mbedtls_sha512(two, 80, h, 0); T(mbedtls_mpi_read_binary(&x, h, 64));
	/* S = (B - k * g^x) ^ (a + u * x) */
	T(mbedtls_mpi_exp_mod(&t, &g, &x, &n, &rr)); T(mbedtls_mpi_mul_mpi(&t, &t, &k)); T(mbedtls_mpi_sub_mpi(&t, &b, &t)); T(mbedtls_mpi_mod_mpi(&t, &t, &n));
	T(mbedtls_mpi_mul_mpi(&e, &u, &x)); T(mbedtls_mpi_add_mpi(&e, &e, &a)); T(mbedtls_mpi_exp_mod(&t, &t, &e, &n, &rr));
	size_t sn = mbedtls_mpi_size(&t);
	T(mbedtls_mpi_write_binary(&t, s, sn)); mbedtls_sha512(s, sn, K, 0);
	/* M = H(H(N) ^ H(g) | H(user) | salt | A | B | K) */
	T(mbedtls_mpi_write_binary(&n, two, P)); mbedtls_sha512(two, P, h, 0); two[0] = 5; mbedtls_sha512(two, 1, h2, 0);
	u8 *q = msg;
	for (int i = 0; i < 64; i++) *q++ = h[i] ^ h2[i];
	mbedtls_sha512((const u8 *)"Pair-Setup", 10, q, 0); q += 64;
	memcpy(q, salt, 16); q += 16; memcpy(q, A, P); q += P; memcpy(q, B, bn); q += bn; memcpy(q, K, 64); q += 64;
	mbedtls_sha512(msg, q - msg, M, 0);
	memcpy(msg, A, P); memcpy(msg + P, M, 64); memcpy(msg + P + 64, K, 64);
	mbedtls_sha512(msg, P + 128, tvproof, 0);
	bad = 0;
end:
	for (int i = 0; i < 10; i++) mbedtls_mpi_free(all[i]);
	return bad;
}
enum { FINE = 0, BROKEN = -1, REFUSED = -2, CANCELLED = -3 };
/* transient: no PIN, nothing is kept; the secret becomes the session's. Otherwise p is filled in. */
static int pair_setup(air *a, int transient, pairing *p)
{
	u8 q[1200], salt[16], B[P], A[P], M[64], K[64], proof[64], got[64], key[32], x[32], err, nonce[12];
	char r[4096], code[16] = "3939";
	const char *hk = transient ? HKP("4") : HKP("3");
	size_t n, k, bn;
	n = 0;
	int st = ask(a, "POST", "/pair-pin-start", 0, hk, NULL, 0, r, sizeof(r), &k);
	if (st < 0) return BROKEN;
	n += tlv_put(q + n, T_METHOD, "\0", 1); n += tlv_put(q + n, T_SEQ, "\1", 1);
	if (transient) n += tlv_put(q + n, T_FLAGS, "\x10", 1);
	if (ask(a, "POST", "/pair-setup", 0, hk, q, n, r, sizeof(r), &k) != 200) return REFUSED;
	if (tlv_get((u8 *)r, k, T_ERROR, &err, 1) || tlv_get((u8 *)r, k, T_SALT, salt, 16) != 16 || !(bn = tlv_get((u8 *)r, k, T_KEY, B, P))) return REFUSED;
	if (!transient) {
		pthread_mutex_lock(&mu);
		if (a->me == serial) { pin_given = 0; S.state = BZ_AIR_PIN; snprintf(S.text, sizeof(S.text), "Enter the code on the TV"); }
		pthread_mutex_unlock(&mu);
		for (int done = 0; !done; ) {
			if (over(a)) return CANCELLED;
			if (pump(a, 200)) return BROKEN;
			pthread_mutex_lock(&mu);
			if (pin_given) { done = 1; snprintf(code, sizeof(code), "%s", pin); if (a->me == serial) { S.state = BZ_AIR_WORKING; snprintf(S.text, sizeof(S.text), "Pairing..."); } }
			pthread_mutex_unlock(&mu);
		}
		if (!code[0]) return CANCELLED;
	}
	if (srp(code, salt, B, bn, A, M, K, proof)) return BROKEN;
	n = tlv_put(q, T_SEQ, "\3", 1); n += tlv_put(q + n, T_KEY, A, P); n += tlv_put(q + n, T_PROOF, M, 64);
	if (ask(a, "POST", "/pair-setup", 0, hk, q, n, r, sizeof(r), &k) != 200) return REFUSED;
	if (tlv_get((u8 *)r, k, T_ERROR, &err, 1) || tlv_get((u8 *)r, k, T_PROOF, got, 64) != 64 || memcmp(got, proof, 64)) return REFUSED;
	if (transient) { memcpy(a->shared, K, 64); a->nshared = 64; return FINE; }
	/* our name and key, signed */
	u8 pk[32], in[512], m[32 + 36 + 32], sig[64], *e = q + 700, rnd[16];
	if (bz_random(NULL, rnd, 16) || crypto_sign_keypair(pk, p->sk)) return BROKEN;
	snprintf(p->me, sizeof(p->me), "%02x%02x%02x%02x-%02x%02x-4%01x%02x-8%01x%02x-%02x%02x%02x%02x%02x%02x", rnd[0], rnd[1], rnd[2], rnd[3], rnd[4], rnd[5], rnd[6] & 15, rnd[7], rnd[8] & 15, rnd[9],
		rnd[10], rnd[11], rnd[12], rnd[13], rnd[14], rnd[15]);
	hkdf("Pair-Setup-Controller-Sign-Salt", "Pair-Setup-Controller-Sign-Info", K, 64, x);
	hkdf("Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info", K, 64, key);
	memcpy(m, x, 32); memcpy(m + 32, p->me, 36); memcpy(m + 68, pk, 32); sign(p->sk, m, 100, sig);
	n = tlv_put(in, T_ID, p->me, 36); n += tlv_put(in + n, T_KEY, pk, 32); n += tlv_put(in + n, T_SIGNATURE, sig, 64);
	name_nonce("PS-Msg05", nonce);
	if (seal(key, nonce, NULL, 0, in, n, e)) return BROKEN;
	k = tlv_put(q, T_SEQ, "\5", 1); k += tlv_put(q + k, T_DATA, e, n + 16);
	if (ask(a, "POST", "/pair-setup", 0, hk, q, k, r, sizeof(r), &k) != 200) return REFUSED;
	n = tlv_get((u8 *)r, k, T_DATA, q, 500);
	name_nonce("PS-Msg06", nonce);
	if (n < 17 || unseal(key, nonce, NULL, 0, q, n - 16, in)) return REFUSED;       /* only who knows the PIN can have written this */
	k = tlv_get(in, n - 16, T_ID, (u8 *)p->tvid, sizeof(p->tvid) - 1);
	p->tvid[k] = 0;
	return k && !strpbrk(p->tvid, " \t\r\n") && tlv_get(in, n - 16, T_KEY, p->tvkey, 32) == 32 ? FINE : REFUSED;
}
static int pair_verify(air *a, const pairing *p)
{
	u8 sec[32], pub[32], tv[32], q[600], d[400], key[32], m[200], sig[64], nonce[12], err;
	char r[2048], id[80];
	size_t n, k, il, ml = strlen(p->me);
	if (bz_random(NULL, sec, 32)) return BROKEN;
	crypto_scalarmult_base(pub, sec);
	n = tlv_put(q, T_SEQ, "\1", 1); n += tlv_put(q + n, T_KEY, pub, 32);
	int st = ask(a, "POST", "/pair-verify", 0, HKP("3"), q, n, r, sizeof(r), &k);
	if (st < 0) return BROKEN;
	if (st != 200 || tlv_get((u8 *)r, k, T_KEY, tv, 32) != 32 || (n = tlv_get((u8 *)r, k, T_DATA, d, sizeof(d))) < 17) return REFUSED;
	crypto_scalarmult(a->shared, sec, tv); a->nshared = 32;
	hkdf("Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info", a->shared, 32, key);
	name_nonce("PV-Msg02", nonce);
	if (unseal(key, nonce, NULL, 0, d, n - 16, q)) return REFUSED;
	il = tlv_get(q, n - 16, T_ID, (u8 *)id, sizeof(id) - 1); id[il] = 0;
	if (tlv_get(q, n - 16, T_SIGNATURE, sig, 64) != 64 || strcmp(id, p->tvid)) return REFUSED;
	memcpy(m, tv, 32); memcpy(m + 32, id, il); memcpy(m + 32 + il, pub, 32);
	if (!signed_by(p->tvkey, m, 64 + il, sig)) return REFUSED;
	memcpy(m, pub, 32); memcpy(m + 32, p->me, ml); memcpy(m + 32 + ml, tv, 32); sign(p->sk, m, 64 + ml, sig);
	n = tlv_put(d, T_ID, p->me, ml); n += tlv_put(d + n, T_SIGNATURE, sig, 64);
	name_nonce("PV-Msg03", nonce);
	u8 e[300];
	if (seal(key, nonce, NULL, 0, d, n, e)) return BROKEN;
	k = tlv_put(q, T_SEQ, "\3", 1); k += tlv_put(q + k, T_DATA, e, n + 16);
	st = ask(a, "POST", "/pair-verify", 0, HKP("3"), q, k, r, sizeof(r), &k);
	if (st < 0) return BROKEN;
	return st == 200 && !tlv_get((u8 *)r, k, T_ERROR, &err, 1) ? FINE : REFUSED;
}

/* ---- property lists: writing a flat one, and finding a number in one ---- */
typedef struct { u8 b[4096]; size_t n; uint16_t at[80]; int objs, keys; u8 ref[80]; int bad; } plist;
static void pl_obj(plist *p) { if (p->objs < 80) p->at[p->objs++] = p->n; else p->bad = 1; }
static void pl_raw(plist *p, const void *v, size_t n) { if (p->n + n > sizeof(p->b)) { p->bad = 1; return; } memcpy(p->b + p->n, v, n); p->n += n; }
static void pl_int(plist *p, uint32_t v) { u8 o[5] = { 0x12, v >> 24, v >> 16, v >> 8, v }; pl_raw(p, o, 5); }
static void pl_text(plist *p, const char *s) { size_t n = strlen(s); u8 h = 0x50 | (n < 15 ? n : 15); pl_raw(p, &h, 1); if (n >= 15) pl_int(p, n); pl_raw(p, s, n); }
static void pl_key(plist *p, const char *k) { if (!p->n) { p->n = 8; memcpy(p->b, "bplist00", 8); } pl_obj(p); pl_text(p, k); pl_obj(p); p->keys++; }
static void pl_str(plist *p, const char *k, const char *v) { pl_key(p, k); pl_text(p, v); }
static void pl_num(plist *p, const char *k, uint32_t v) { pl_key(p, k); pl_int(p, v); }
static void pl_bool(plist *p, const char *k, int v) { u8 o = v ? 9 : 8; pl_key(p, k); pl_raw(p, &o, 1); }
static void pl_real(plist *p, const char *k, double v) { uint64_t u; u8 o[9] = { 0x23 }; memcpy(&u, &v, 8); for (int i = 0; i < 8; i++) o[1 + i] = u >> (56 - 8 * i); pl_key(p, k); pl_raw(p, o, 9); }
static size_t pl_end(plist *p)          /* the size, 0: did not fit */
{
	pl_obj(p);
	size_t top = p->n;
	u8 h = 0xd0 | (p->keys < 15 ? p->keys : 15), t[32] = { 0 };
	pl_raw(p, &h, 1); if (p->keys >= 15) pl_int(p, p->keys);
	for (int i = 0; i < 2 * p->keys; i += 2) { u8 r = i; pl_raw(p, &r, 1); }
	for (int i = 1; i < 2 * p->keys; i += 2) { u8 r = i; pl_raw(p, &r, 1); }
	size_t table = p->n;
	if (p->bad || p->objs != 2 * p->keys + 1) return 0;
	p->at[p->objs - 1] = top;
	for (int i = 0; i < p->objs; i++) { u8 o[2] = { p->at[i] >> 8, p->at[i] }; pl_raw(p, o, 2); }
	t[6] = 2; t[7] = 1; t[15] = p->objs; t[23] = p->objs - 1; t[30] = table >> 8; t[31] = table;
	pl_raw(p, t, 32);
	return p->bad ? 0 : p->n;
}
static uint64_t be(const u8 *b, int n) { uint64_t v = 0; while (n--) v = v << 8 | *b++; return v; }
static int number(const char *s, size_t n, const char *key, double *v)  /* of the outermost dictionary; 1: found (a dictionary counts, as 0) */
{
	const u8 *b = (const u8 *)s; size_t kl = strlen(key);
	if (n < 40 || memcmp(b, "bplist00", 8)) {
		char k[80]; const char *f;
		snprintf(k, sizeof(k), "<key>%s</key>", key);
		if (!(f = memmem(s, n, k, strlen(k)))) return 0;
		f += strlen(k); f += strspn(f, " \t\r\n");      /* the caller put a 0 at the end */
		*v = !strncmp(f, "<real>", 6) ? strtod(f + 6, NULL) : !strncmp(f, "<integer>", 9) ? strtod(f + 9, NULL) : !strncmp(f, "<true", 5);
		return 1;
	}
	const u8 *t = b + n - 32; int os = t[6], rs = t[7];
	uint64_t objs = be(t + 8, 8), root = be(t + 16, 8), table = be(t + 24, 8), end = n - 32;
	if (os < 1 || os > 8 || rs < 1 || rs > 8 || table >= end || objs > (end - table) / os || root >= objs) return 0;
#define AT(i) be(b + table + (i) * os, os)
	uint64_t o = AT(root), c;
	if (o >= end || b[o] >> 4 != 0xd) return 0;
	c = b[o++] & 15;
	if (c == 15) { if (o >= end || b[o] >> 4 != 1) return 0; int l = 1 << (b[o] & 15); if (l > 8 || o + 1 + l > end) return 0; c = be(b + o + 1, l); o += 1 + l; }
	if (c > n || o + 2 * c * rs > end) return 0;
	for (uint64_t i = 0; i < c; i++) {
		uint64_t kr = be(b + o + i * rs, rs), vr = be(b + o + (c + i) * rs, rs), k, x, l;
		if (kr >= objs || vr >= objs) return 0;
		k = AT(kr); x = AT(vr);
		if (k >= end || x >= end || b[k] >> 4 != 5) continue;
		l = b[k++] & 15;
		if (l == 15) { if (k + 2 > end || b[k] != 0x10) continue; l = b[k + 1]; k += 2; }
		if (l != kl || k + l > end || memcmp(b + k, key, l)) continue;
		int kind = b[x] >> 4, w = 1 << (b[x] & 15);
		*v = 0;
		if (kind == 1 && w <= 8 && x + 1 + w <= end) *v = (double)be(b + x + 1, w);
		else if (kind == 2 && w == 8 && x + 9 <= end) { uint64_t u = be(b + x + 1, 8); memcpy(v, &u, 8); }
		else if (kind == 2 && w == 4 && x + 5 <= end) { uint32_t u = be(b + x + 1, 4); float f; memcpy(&f, &u, 4); *v = f; }
		else if (b[x] == 9) *v = 1;
		return 1;
	}
	return 0;
}

/* ---- playing ---- */
static void say(air *a, int state, const char *text) { pthread_mutex_lock(&mu); if (a->me == serial) { S.state = state; snprintf(S.text, sizeof(S.text), "%s", text); } pthread_mutex_unlock(&mu); }
static void hang_up(air *a)
{
	if (a->fd >= 0) close(a->fd);
	if (a->ev >= 0) close(a->ev);
	if (a->udp >= 0) close(a->udp);
	a->fd = a->ev = a->udp = -1; a->n = a->nev = a->cseq = 0;
	memset(&a->c, 0, sizeof(a->c)); memset(&a->e, 0, sizeof(a->e));
}
static int dial(air *a, const bz_tv *tv)
{
	struct sockaddr_storage s; socklen_t n = sizeof(s);
	hang_up(a);
	if ((a->fd = bz_dial(a->ip, tv->port, 6000, over, a)) < 0) return -1;
	strcpy(a->self, "0.0.0.0");
	if (!getsockname(a->fd, (struct sockaddr *)&s, &n) && s.ss_family == AF_INET) inet_ntop(AF_INET, &((struct sockaddr_in *)&s)->sin_addr, a->self, sizeof(a->self));
	return 0;
}
static void uuid(char o[37])
{
	u8 r[16]; bz_random(NULL, r, 16);
	sprintf(o, "%02X%02X%02X%02X-%02X%02X-4%X%02X-8%X%02X-%02X%02X%02X%02X%02X%02X", r[0], r[1], r[2], r[3], r[4], r[5], r[6] & 15, r[7], r[8] & 15, r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
}
static void lock_line(air *a)
{
	hkdf("Control-Salt", "Control-Write-Encryption-Key", a->shared, a->nshared, a->c.out);
	hkdf("Control-Salt", "Control-Read-Encryption-Key", a->shared, a->nshared, a->c.in);
	a->c.on = 1;
}
#define SESSION "User-Agent: %s\r\nContent-Type: application/x-apple-binary-plist\r\nX-Apple-ProtocolVersion: 1\r\nX-Apple-Session-ID: %s\r\nX-Apple-Stream-ID: 1\r\n"
#define BPLIST "Content-Type: application/x-apple-binary-plist\r\n"
/* gets to a verified connection; NULL, or what went wrong ("" when cancelled) */
static const char *join(air *a, const bz_tv *tv, int v2, int *locked)
{
	pairing p;
	int transient = !!(tv->features & (F_SYSTEM_PAIRING | F_CORE_PAIRING)), r;
	const char *gone = "The TV does not answer";
	*locked = 0;
	if (dial(a, tv)) return over(a) ? "" : gone;
	if (load(tv->id, &p)) {
		r = pair_verify(a, &p);
		if (r == FINE) { *locked = 1; return NULL; }
		if (r != REFUSED) return over(a) ? "" : gone;
		store(tv->id, NULL);            /* the TV has forgotten us */
		if (dial(a, tv)) return over(a) ? "" : gone;
	}
	if (!(tv->flags & SF_PIN)) {
		if (!transient && !v2) return NULL;
		r = pair_setup(a, 1, NULL);
		if (r == FINE) { *locked = 1; return NULL; }
		if (dial(a, tv)) return over(a) ? "" : gone;
	}
	r = pair_setup(a, 0, &p);
	if (r == CANCELLED) return "";
	if (r == BROKEN) return over(a) ? "" : "The connection to the TV was lost";
	if (r == REFUSED) return "Pairing did not work. Was the code right?";
	store(tv->id, &p);
	if (dial(a, tv)) return gone;
	if (pair_verify(a, &p) != FINE) return "The TV did not accept the pairing";
	*locked = 1;
	return NULL;
}
typedef struct { bz_tv tv; char *url; unsigned me; } job;
static const char *session(air *a, const job *j)
{
	int v2 = !!(j->tv.features & (F_MEDIA_CONTROL | F_CORE_PAIRING)), locked, st;
	char r[8192], sid[37], h[400];
	const char *why;
	double v;
	size_t n;
	plist *p;
	if ((why = join(a, &j->tv, v2, &locked))) return why;
	if (locked) lock_line(a);
	if (!(p = calloc(1, sizeof(*p)))) return "No memory";
	uuid(sid);
	say(a, BZ_AIR_WORKING, "Starting the video...");
	if (v2) {
		struct sockaddr_in me = { .sin_family = AF_INET }; socklen_t ml = sizeof(me);
		a->udp = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		if (bind(a->udp, (struct sockaddr *)&me, sizeof(me)) || getsockname(a->udp, (struct sockaddr *)&me, &ml)) { free(p); return "No network"; }
		pl_str(p, "deviceID", "AA:BB:CC:DD:EE:FF"); pl_str(p, "macAddress", "AA:BB:CC:DD:EE:FF"); pl_str(p, "sessionUUID", sid);
		pl_num(p, "timingPort", ntohs(me.sin_port)); pl_str(p, "timingProtocol", "NTP"); pl_bool(p, "isMultiSelectAirPlay", 1); pl_bool(p, "groupContainsGroupLeader", 0);
		pl_str(p, "model", "iPhone14,3"); pl_str(p, "name", "Tidepool"); pl_str(p, "osBuildVersion", "20F66"); pl_str(p, "osName", "iPhone OS"); pl_str(p, "osVersion", "16.5");
		pl_bool(p, "senderSupportsRelay", 0); pl_str(p, "sourceVersion", "690.7.1"); pl_bool(p, "statsCollectionEnabled", 0);
		n = pl_end(p);
		st = ask(a, "SETUP", NULL, 1, BPLIST, p->b, n, r, sizeof(r), &n);
		if (st != 200) { free(p); return over(a) ? "" : "The TV does not want to play now"; }
		if (number(r, n, "eventPort", &v) && v >= 1 && v < 65536) {
			for (int i = 0; i < 5 && a->ev < 0 && !over(a); i++) { a->ev = bz_dial(a->ip, (int)v, 3000, over, a); if (a->ev < 0) usleep(300000); }
			hkdf("Events-Salt", "Events-Read-Encryption-Key", a->shared, a->nshared, a->e.out);     /* the other way round: this line is the TV's */
			hkdf("Events-Salt", "Events-Write-Encryption-Key", a->shared, a->nshared, a->e.in);
			a->e.on = locked;
		}
		ask(a, "RECORD", NULL, 1, NULL, NULL, 0, NULL, 0, NULL);
		memset(p, 0, sizeof(*p));
		pl_str(p, "Content-Location", j->url); pl_real(p, "Start-Position-Seconds", 0); pl_str(p, "uuid", sid); pl_num(p, "streamType", 1); pl_str(p, "mediaType", "file");
		pl_bool(p, "mightSupportStorePastisKeyRequests", 1); pl_num(p, "playbackRestrictions", 0); pl_real(p, "volume", 1); pl_num(p, "referenceRestrictions", 3);
		pl_str(p, "SenderMACAddress", "AA:BB:CC:DD:EE:FF"); pl_str(p, "model", "iPhone14,3"); pl_str(p, "clientBundleID", "tidepool.tv"); pl_str(p, "clientProcName", "tidepool"); pl_str(p, "osBuildVersion", "20F66"); pl_real(p, "rate", 1);
	} else { pl_str(p, "Content-Location", j->url); pl_real(p, "Start-Position", 0); pl_str(p, "X-Apple-Session-ID", sid); }
	n = pl_end(p);
	snprintf(h, sizeof(h), SESSION, v2 ? "AirPlay/550.10" : "MediaControl/1.0", sid);
	for (int i = 0; ; i++) {
		st = n ? ask(a, "POST", "/play", 0, h, p->b, n, r, sizeof(r), NULL) : 414;
		if (st != 500 || i == 2 || over(a)) break;      /* Apple TVs do this now and then; it works the next time */
		usleep(1000000);
	}
	if (st != 200 && !over(a)) { free(p); return st < 0 ? "The connection to the TV was lost" : n ? "The TV cannot play this video" : "That video's address is too long"; }
	if (v2) {
		memset(p, 0, sizeof(*p)); pl_num(p, "value", 0); n = pl_end(p);
		ask(a, "PUT", "/setProperty?actionAtItemEnd", 1, BPLIST, p->b, n, NULL, 0, NULL);
		ask(a, "POST", "/rate?value=1.000000", 1, NULL, NULL, 0, NULL, 0, NULL);
	}
	free(p);
	int paused = 0, idle = 0, started = 0;
	for (long long tick = 0; !over(a); ) {
		if (pump(a, 200)) return started ? NULL : "The connection to the TV was lost";
		pthread_mutex_lock(&mu); int want = want_pause; pthread_mutex_unlock(&mu);
		if (started && want != paused) { ask(a, "POST", want ? "/rate?value=0.000000" : "/rate?value=1.000000", v2, NULL, NULL, 0, NULL, 0, NULL); paused = want; tick = 0; }
		if (now_ms() < tick) continue;
		tick = now_ms() + 2000;
		if (v2) ask(a, "POST", "/feedback", 1, NULL, NULL, 0, NULL, 0, NULL);
		st = ask(a, "GET", "/playback-info", 0, NULL, NULL, 0, r, sizeof(r), &n);
		if (st < 0) return over(a) || started ? NULL : "The connection to the TV was lost";
		if (st == 200 && number(r, n, "error", &v)) return "The TV cannot play this video";
		if (st == 200 && number(r, n, "duration", &v)) {
			double at = 0;
			number(r, n, "position", &at);
			started = 1; idle = 0;
			pthread_mutex_lock(&mu);
			if (a->me == serial) { S.state = paused ? BZ_AIR_PAUSED : BZ_AIR_PLAYING; S.at = at; S.length = v; S.text[0] = 0; }
			pthread_mutex_unlock(&mu);
		} else if (++idle > (started ? 2 : 10)) return started ? NULL : "The TV did not start the video";
	}
	/* stopped from here: say so on a line that is still open */
	a->me = serial;
	ask(a, "POST", "/stop", v2, NULL, NULL, 0, NULL, 0, NULL);
	return "";
}
static void *run(void *v)
{
	job *j = v;
	air *a = calloc(1, sizeof(*a));
	pthread_mutex_lock(&turn);      /* the one before is saying goodbye */
	if (a && (a->buf = malloc(BUF))) {
		u8 r[12];
		a->fd = a->ev = a->udp = -1; a->me = j->me;
		bz_random(NULL, r, 12); memcpy(&a->session, r, 4); hex(r + 4, 8, a->dacp);
		snprintf(a->ip, sizeof(a->ip), "%s", j->tv.ip);
		const char *why = over(a) ? "" : session(a, j);
		if (!why) say(a, BZ_AIR_ENDED, "The video has ended");
		else if (*why) say(a, BZ_AIR_FAILED, why);
		else if (a->me == j->me) say(a, BZ_AIR_IDLE, "");
		hang_up(a); free(a->buf);
	}
	pthread_mutex_unlock(&turn);
	if (a) { mbedtls_platform_zeroize(a, sizeof(*a)); free(a); }
	free(j->url); free(j);
	return NULL;
}
int bz_air_play(const bz_tv *tv, const char *url)
{
	pthread_t t; pthread_attr_t at;
	job *j = malloc(sizeof(*j));
	if (!j) return -1;
	j->tv = *tv; j->url = strdup(url);
	pthread_mutex_lock(&mu);
	j->me = ++serial; want_pause = 0; pin_given = 0;
	S = (bz_air_now){ .state = BZ_AIR_WORKING, .text = "Connecting..." };
	snprintf(S.tv, sizeof(S.tv), "%s", tv->name);
	pthread_mutex_unlock(&mu);
	pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
	int r = j->url ? pthread_create(&t, &at, run, j) : -1;
	pthread_attr_destroy(&at);
	if (r) { free(j->url); free(j); bz_air_stop(); return -1; }
	return 0;
}

/* ---- finding TVs: questions by mDNS from an ordinary port, so that the answers come straight back to us ---- */
static int name_at(const u8 *b, int n, int at, char *o, int max)        /* where the name ends in the message, or -1. Dots inside a label become \1 */
{
	int end = -1, k = 0;
	for (int hops = 0; ; ) {
		if (at >= n) return -1;
		int l = b[at];
		if (l >= 0xc0) { if (at + 1 >= n || ++hops > 20) return -1; if (end < 0) end = at + 2; at = (l & 63) << 8 | b[at + 1]; continue; }
		if (l > 63 || at + 1 + l > n) return -1;
		at++;
		if (!l) break;
		if (k + l + 2 > max) return -1;
		if (k) o[k++] = '.';
		for (int i = 0; i < l; i++) o[k++] = b[at + i] == '.' ? 1 : b[at + i] ? b[at + i] : '?';
		at += l;
	}
	o[k] = 0;
	return end < 0 ? at : end;
}
static int question(u8 *b, const char *name, int type)
{
	int n = 12;
	memset(b, 0, 12); b[5] = 1;
	while (*name) { int l = strcspn(name, "."); if (l > 63 || n + l > 300) return 0; b[n++] = l; for (int i = 0; i < l; i++) b[n++] = name[i] == 1 ? '.' : name[i]; name += l; if (*name) name++; }
	b[n++] = 0; b[n++] = type >> 8; b[n++] = type; b[n++] = 0; b[n++] = 1;
	return n;
}
typedef struct { char full[256], host[256], ip[48], id[64]; int port, txt; uint64_t ft; unsigned sf; } seen;
static seen *see(seen *v, int *n, const char *full)
{
	size_t l = strlen(full);
	if (l < 20 || strcasecmp(full + l - 20, "._airplay._tcp.local")) return NULL;
	for (int i = 0; i < *n; i++) if (!strcasecmp(v[i].full, full)) return &v[i];
	if (*n >= 16) return NULL;
	memset(&v[*n], 0, sizeof(*v)); strcpy(v[*n].full, full);
	return &v[(*n)++];
}
static void answer(const u8 *b, int n, const char *from, seen *v, int *nv)
{
	char nm[256], to[256];
	if (n < 12 || !(b[2] & 0x80)) return;
	int q = b[4] << 8 | b[5], rr = (b[6] << 8 | b[7]) + (b[8] << 8 | b[9]) + (b[10] << 8 | b[11]), start = 12;
	while (q--) { if ((start = name_at(b, n, start, nm, sizeof(nm))) < 0 || (start += 4) > n) return; }
	for (int pass = 0; pass < 2; pass++)            /* addresses last: they belong to names learned before */
	for (int i = 0, at = start; i < rr; i++) {
		if ((at = name_at(b, n, at, nm, sizeof(nm))) < 0 || at + 10 > n) return;
		int type = b[at] << 8 | b[at + 1], l = b[at + 8] << 8 | b[at + 9], d = at + 10;
		seen *s;
		if (d + l > n) return;
		at = d + l;
		if (pass) { if (type == 1 && l == 4) for (int k = 0; k < *nv; k++) if (!strcasecmp(v[k].host, nm)) inet_ntop(AF_INET, b + d, v[k].ip, sizeof(v[k].ip)); continue; }
		if (type == 12 && !strcasecmp(nm, "_airplay._tcp.local") && name_at(b, n, d, to, sizeof(to)) > 0) { if ((s = see(v, nv, to)) && !s->ip[0]) snprintf(s->ip, sizeof(s->ip), "%s", from); }
		else if (type == 33 && l > 6 && (s = see(v, nv, nm)) && name_at(b, n, d + 6, to, sizeof(to)) > 0) { s->port = b[d + 4] << 8 | b[d + 5]; strcpy(s->host, to); if (!s->ip[0]) snprintf(s->ip, sizeof(s->ip), "%s", from); }
		else if (type == 16 && (s = see(v, nv, nm))) {
			s->txt = 1;
			for (int k = d; k < at && k + 1 + b[k] <= at; k += 1 + b[k]) {
				char t[256]; unsigned lo = 0, hi = 0;
				memcpy(t, b + k + 1, b[k]); t[b[k]] = 0;
				if (!strncasecmp(t, "features=", 9) || !strncasecmp(t, "ft=", 3)) { if (sscanf(strchr(t, '=') + 1, "%x,%x", &lo, &hi) > 0) s->ft = (uint64_t)hi << 32 | lo; }
				else if (!strncasecmp(t, "flags=", 6) || !strncasecmp(t, "sf=", 3)) sscanf(strchr(t, '=') + 1, "%x", &s->sf);
				else if (!strncasecmp(t, "deviceid=", 9)) snprintf(s->id, sizeof(s->id), "%.63s", t + 9);
			}
		}
	}
}
int bz_air_find(bz_tv *tv, int max, int ms)
{
	seen *v = calloc(16, sizeof(*v));
	const char *fake = getenv("TP_AIRPLAY");        /* tests: "address:port:features:flags" */
	int n = 0, k = 0, fd = v ? socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0) : -1;
	struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(5353) };
	u8 q[400], b[9000];
	if (fake && max > 0) {
		unsigned long long ft = 0; int port = 0; unsigned sf = 0;
		memset(tv, 0, sizeof(*tv));
		if (sscanf(fake, "%47[^:]:%d:%llx:%x", tv->ip, &port, &ft, &sf) == 4) { strcpy(tv->name, "Living Room"); strcpy(tv->id, "test"); tv->port = port; tv->features = ft; tv->flags = sf; k = 1; }
	}
	if (fd < 0) { free(v); return k; }
	inet_pton(AF_INET, "224.0.0.251", &to.sin_addr);
	long long end = now_ms() + ms, ask_at = 0;
	for (long long t; (t = now_ms()) < end; ) {
		if (t >= ask_at) {
			ask_at = t + 900;
			int l = question(q, "_airplay._tcp.local", 12);
			sendto(fd, q, l, 0, (struct sockaddr *)&to, sizeof(to));
			for (int i = 0; i < n; i++) {
				if (!v[i].port && (l = question(q, v[i].full, 33))) sendto(fd, q, l, 0, (struct sockaddr *)&to, sizeof(to));
				if (!v[i].txt && (l = question(q, v[i].full, 16))) sendto(fd, q, l, 0, (struct sockaddr *)&to, sizeof(to));
			}
		}
		struct pollfd p = { .fd = fd, .events = POLLIN };
		if (poll(&p, 1, 100) <= 0) continue;
		struct sockaddr_in from; socklen_t fl = sizeof(from); char ip[48];
		int l = recvfrom(fd, b, sizeof(b), MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
		if (l > 0 && inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip))) answer(b, l, ip, v, &n);
	}
	close(fd);
	for (int i = 0; i < n && k < max; i++) if (v[i].port && v[i].ip[0] && (!v[i].ft || v[i].ft & (1ull | 1ull << 4 | 1ull << 49))) {      /* only those that show video, not speakers */
		bz_tv *t = &tv[k++];
		memset(t, 0, sizeof(*t));
		snprintf(t->name, sizeof(t->name), "%.*s", (int)strlen(v[i].full) - 20, v[i].full);
		for (char *c = t->name; *c; c++) if (*c == 1) *c = '.';
		snprintf(t->id, sizeof(t->id), "%s", v[i].id[0] ? v[i].id : v[i].ip);
		for (char *c = t->id; *c; c++) if ((unsigned char)*c <= ' ') *c = '_';
		strcpy(t->ip, v[i].ip); t->port = v[i].port; t->features = v[i].ft; t->flags = v[i].sf;
	}
	free(v);
	return k;
}
