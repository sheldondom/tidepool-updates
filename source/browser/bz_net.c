/* Addresses, and HTTP/HTTPS downloads. One connection is kept open: a TLS handshake takes the iPod about as long as a whole small page. */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include "bz.h"

#define WAIT 20000                      /* ms without anything from the other side */
#define HEAD_MAX 32768
const char *bz_ca_file;
extern const unsigned char bz_ca_pem[];
extern const unsigned bz_ca_pem_len;    /* with the 0 at the end */

int bz_random(void *ctx, unsigned char *p, size_t n)
{
	(void)ctx;
	while (n) { ssize_t k = getrandom(p, n, 0); if (k < 0) { if (errno == EINTR) continue; return -1; } p += k; n -= k; }
	return 0;
}

/* ---- addresses ---- */
static int has_scheme(const char *s)    /* the length with the colon, or 0 */
{
	int i = 0;
	if (!isalpha((unsigned char)s[0])) return 0;
	while (isalnum((unsigned char)s[i]) || s[i] == '+' || s[i] == '-' || s[i] == '.') i++;
	return s[i] == ':' ? i + 1 : 0;
}
static size_t origin(const char *u) { const char *p = strstr(u, "://"); return p ? (size_t)(p + 3 - u) + strcspn(p + 3, "/?#") : 0; }
char *bz_resolve(const char *base, const char *ref)
{
	size_t n = strlen(ref), bl = base ? strlen(base) : 0, o;
	char *r = malloc(n + 1), *u = malloc(bl + n + 16), *out = NULL, *p, *q;
	if (!r || !u) goto end;
	while (*ref && (unsigned char)*ref <= ' ') ref++;
	for (p = r; *ref; ref++) if (*ref != '\t' && *ref != '\n' && *ref != '\r') *p++ = *ref;
	while (p > r && (unsigned char)p[-1] <= ' ') p--;
	*p = 0;
	if (!*r || *r == '#') goto end;
	if (has_scheme(r)) {
		if (strncasecmp(r, "http://", 7) && strncasecmp(r, "https://", 8)) goto end;
		strcpy(u, r);
	} else {
		if (!base || !(o = origin(base))) goto end;
		if (r[0] == '/' && r[1] == '/') sprintf(u, "%.*s%s", (int)(strchr(base, ':') + 1 - base), base, r);
		else if (r[0] == '/') sprintf(u, "%.*s%s", (int)o, base, r);
		else {
			size_t e = o + strcspn(base + o, "?#");
			if (r[0] != '?') while (e > o && base[e - 1] != '/') e--;
			sprintf(u, "%.*s%s%s", (int)e, base, e == o ? "/" : "", r);
		}
	}
	u[strcspn(u, "#")] = 0;
	for (p = u; *p && *p != ':'; p++) *p = tolower((unsigned char)*p);
	o = origin(u);
	if (o == (size_t)(strstr(u, "://") + 3 - u) || memchr(u, '@', o)) goto end;    /* no names or passwords in addresses */
	for (p = u; p < u + o; p++) { if ((unsigned char)*p <= ' ' || (unsigned char)*p > '~' || *p == '\\') goto end; *p = tolower((unsigned char)*p); }
	/* the path without . and .. ; anything that may not be in a request is written as %XX */
	if (!(out = malloc(o + strlen(u + o) * 3 + 2))) goto end;
	memcpy(out, u, o); q = out + o; p = u + o;
	if (*p != '/') *q++ = '/';
	while (*p == '/') {
		size_t s = 1 + strcspn(p + 1, "/?");
		if (s == 2 && p[1] == '.') { p += 2; if (*p != '/') *q++ = '/'; continue; }
		if (s == 3 && p[1] == '.' && p[2] == '.') {
			p += 3; while (q > out + o && *--q != '/') ;
			if (*p != '/') *q++ = '/';
			continue;
		}
		for (size_t i = 0; i < s; i++, p++)
			if ((unsigned char)*p <= ' ' || (unsigned char)*p > '~' || strchr("\"<>\\^`{|}", *p)) q += sprintf(q, "%%%02X", (unsigned char)*p); else *q++ = *p;
	}
	for (; *p; p++)
		if ((unsigned char)*p <= ' ' || (unsigned char)*p > '~' || strchr("\"<>", *p)) q += sprintf(q, "%%%02X", (unsigned char)*p); else *q++ = *p;
	*q = 0;
end:
	free(r); free(u);
	return out;
}
char *bz_quote(const char *s)
{
	char *o = malloc(strlen(s) * 3 + 1), *q = o;
	if (!o) return NULL;
	for (; *s; s++)
		if (isalnum((unsigned char)*s) || strchr("-_.~", *s)) *q++ = *s;
		else if (*s == ' ') *q++ = '+';
		else q += sprintf(q, "%%%02X", (unsigned char)*s);
	*q = 0;
	return o;
}
char *bz_from_typed(const char *t)
{
	char *u = NULL, *r;
	while (*t == ' ') t++;
	size_t n = strlen(t), h = strcspn(t, "/?:");
	while (n && t[n - 1] == ' ') n--;
	if (!n) return NULL;
	if (strcasestr(t, "http://") == t || strcasestr(t, "https://") == t) return bz_resolve(NULL, t);
	const char *dot = memchr(t, '.', h);
	if (!memchr(t, ' ', n) && ((dot && dot > t && dot + 1 < t + h) || (h == 9 && !strncasecmp(t, "localhost", 9)))) {
		if (asprintf(&u, "https://%.*s", (int)n, t) < 0) return NULL;
	} else {
		char *w = strndup(t, n), *q = w ? bz_quote(w) : NULL;
		if (q && asprintf(&u, "https://html.duckduckgo.com/html/?q=%s", q) < 0) u = NULL;
		free(w); free(q);
	}
	r = u ? bz_resolve(NULL, u) : NULL;
	free(u);
	return r;
}
int bz_is_video(const char *u)
{
	static const char *const end[] = { ".mp4", ".m4v", ".mov", ".m3u8" };
	size_t o = origin(u), n = o + strcspn(u + o, "?#");
	for (int i = 0; i < 4; i++) { size_t k = strlen(end[i]); if (n > o + k && !strncasecmp(u + n - k, end[i], k)) return 1; }
	return 0;
}

/* ---- connections ---- */
static long long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static int wait_fd(int fd, int ev, long long until, bz_stop stop, void *arg)    /* 1: ready */
{
	for (;;) {
		struct pollfd p = { .fd = fd, .events = ev };
		if (stop && stop(arg)) return 0;
		long long left = until - now_ms();
		if (left <= 0) return 0;
		int r = poll(&p, 1, left < 200 ? (int)left : 200);
		if (r > 0) return 1;
		if (r < 0 && errno != EINTR) return 0;
	}
}
int bz_dial(const char *host, int port, int ms, bz_stop stop, void *arg)
{
	struct addrinfo h = { .ai_socktype = SOCK_STREAM }, *l = NULL;
	char ps[8];
	int fd = -1;
	snprintf(ps, sizeof(ps), "%d", port);
	if (getaddrinfo(host, ps, &h, &l)) return -1;
	for (struct addrinfo *a = l; a && fd < 0 && !(stop && stop(arg)); a = a->ai_next) {
		int e = 0; socklen_t n = sizeof(e);
		fd = socket(a->ai_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
		if (fd < 0) continue;
		if (connect(fd, a->ai_addr, a->ai_addrlen) && (errno != EINPROGRESS || !wait_fd(fd, POLLOUT, now_ms() + ms, stop, arg)
		    || getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n) || e)) { close(fd); fd = -1; }
	}
	freeaddrinfo(l);
	return fd;
}
static struct { int fd, tls, port, used; char host[256]; mbedtls_ssl_context ssl; bz_stop stop; void *arg; char buf[4096]; int at, n; } K = { .fd = -1 };
static mbedtls_ssl_config conf;
static mbedtls_x509_crt roots;
static int ready;

static int raw_send(void *c, const unsigned char *b, size_t n)
{
	(void)c;
	for (;;) {
		ssize_t r = send(K.fd, b, n, MSG_NOSIGNAL);
		if (r >= 0) return r;
		if (errno == EINTR) continue;
		if (errno != EAGAIN || !wait_fd(K.fd, POLLOUT, now_ms() + WAIT, K.stop, K.arg)) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	}
}
static int raw_recv(void *c, unsigned char *b, size_t n)
{
	(void)c;
	for (;;) {
		ssize_t r = recv(K.fd, b, n, 0);
		if (r >= 0) return r;
		if (errno == EINTR) continue;
		if (errno != EAGAIN || !wait_fd(K.fd, POLLIN, now_ms() + WAIT, K.stop, K.arg)) return MBEDTLS_ERR_SSL_TIMEOUT;
	}
}
static void hang_up(void) { if (K.fd < 0) return; if (K.tls) mbedtls_ssl_free(&K.ssl); close(K.fd); K.fd = -1; }
static const char *tls_up(void)
{
	int r;
	if (!ready) {
		mbedtls_ssl_config_init(&conf); mbedtls_x509_crt_init(&roots);
		if (bz_ca_file) mbedtls_x509_crt_parse_file(&roots, bz_ca_file);
		else mbedtls_x509_crt_parse(&roots, bz_ca_pem, bz_ca_pem_len);          /* a kind it does not know is left out */
		if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT)) return "No memory for a secure connection";
		mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
		mbedtls_ssl_conf_ca_chain(&conf, &roots, NULL);
		mbedtls_ssl_conf_rng(&conf, bz_random, NULL);
		ready = 1;
	}
	mbedtls_ssl_init(&K.ssl);
	if (mbedtls_ssl_setup(&K.ssl, &conf) || mbedtls_ssl_set_hostname(&K.ssl, K.host)) return "No memory for a secure connection";
	mbedtls_ssl_set_bio(&K.ssl, NULL, raw_send, raw_recv, NULL);
	while ((r = mbedtls_ssl_handshake(&K.ssl)) == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) ;
	if (r == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED)
		return mbedtls_ssl_get_verify_result(&K.ssl) & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)
			? "The site's certificate is out of date. Is the clock right?" : "This site could not be trusted: its certificate is wrong";
	return r ? "A secure connection could not be made" : NULL;
}
static int more(void)                   /* bytes into K.buf; 0 at the end, < 0 broken */
{
	int r;
	K.at = K.n = 0;
	if (K.tls) {
		do r = mbedtls_ssl_read(&K.ssl, (unsigned char *)K.buf, sizeof(K.buf)); while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
			|| r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
#endif
			);
		if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) r = 0;
	} else r = raw_recv(NULL, (unsigned char *)K.buf, sizeof(K.buf));
	if (r > 0) K.n = r;
	return r;
}
static int byte(void) { if (K.at >= K.n && more() <= 0) return -1; return (unsigned char)K.buf[K.at++]; }
static int line(char *b, int max)       /* without its end; -1: broken or too long */
{
	int c, n = 0;
	while ((c = byte()) >= 0 && c != '\n') { if (n >= max - 1) return -1; b[n++] = c; }
	if (c < 0) return -1;
	if (n && b[n - 1] == '\r') n--;
	b[n] = 0;
	return n;
}
static int say(const char *b, size_t n)
{
	while (n) {
		int r = K.tls ? mbedtls_ssl_write(&K.ssl, (const unsigned char *)b, n) : raw_send(NULL, (const unsigned char *)b, n);
		if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
		if (r <= 0) return -1;
		b += r; n -= r;
	}
	return 0;
}
/* up to want bytes of the body (want < 0: until the other side ends). 0: fine, 1: r is full, -1: broken */
static int body(bz_reply *r, size_t *cap, long long want, size_t max)
{
	while (want) {
		if (K.at >= K.n) { int k = more(); if (k < 0) return -1; if (!k) return want < 0 ? 0 : -1; }
		size_t k = K.n - K.at;
		if (want > 0 && (long long)k > want) k = want;
		int full = r->len + k > max;
		if (full) k = max - r->len;
		if (r->len + k + 1 > *cap) {
			size_t c = *cap ? *cap * 2 : 16384;
			while (c < r->len + k + 1) c *= 2;
			char *b = realloc(r->body, c);
			if (!b) return -1;
			r->body = b; *cap = c;
		}
		memcpy(r->body + r->len, K.buf + K.at, k); r->len += k; K.at += k;
		if (full) return 1;
		if (want > 0) want -= k;
	}
	return 0;
}
static int once(const char *url, size_t max, bz_reply *r, char *go, size_t gomax)       /* -2: the kept connection was dead */
{
	int tls = !strncmp(url, "https:", 6), port = tls ? 443 : 80, keep = 1, chunked = 0, bad, total = 0, n;
	long long length = -1;
	const char *h = strstr(url, "://") + 3;
	size_t o = origin(url), hl = url + o - h, cap = 0;
	char host[256], l[8192], *req = NULL, *c;
	if (hl >= sizeof(host)) { r->err = "That address is too long"; return -1; }
	memcpy(host, h, hl); host[hl] = 0;
	if (host[0] == '[') { r->err = "That kind of address is not supported"; return -1; }
	if ((c = strchr(host, ':'))) { *c = 0; port = atoi(c + 1); }
	if (!host[0] || port < 1 || port > 65535) { r->err = "That address is not right"; return -1; }
	if (K.fd >= 0 && (K.tls != tls || K.port != port || strcmp(K.host, host))) hang_up();
	int old = K.fd >= 0;
	if (!old) {
		K.fd = bz_dial(host, port, WAIT, K.stop, K.arg);
		if (K.fd < 0) { r->err = "The site did not answer"; return -1; }
		K.tls = tls; K.port = port; K.at = K.n = 0; strcpy(K.host, host);
		if (tls && (r->err = tls_up())) { hang_up(); return -1; }
	}
	n = asprintf(&req, "GET %s HTTP/1.1\r\nHost: %.*s\r\nUser-Agent: Mozilla/5.0 (Linux; Tidepool) TidepoolTV/1.0\r\n"
		"Accept: text/html,image/jpeg,image/png,*/*;q=0.5\r\nAccept-Encoding: identity\r\nAccept-Language: en\r\n\r\n", url + o, (int)hl, h);
	bad = n < 0 || say(req, n) || line(l, sizeof(l)) < 12 || strncmp(l, "HTTP/1.", 7);
	if (n >= 0) free(req);
	if (bad) { hang_up(); if (old) return -2; r->err = "The site did not answer properly"; return -1; }
	if (l[7] == '0') keep = 0;
	r->status = atoi(l + 9);
	r->type[0] = go[0] = 0;
	for (;;) {
		n = line(l, sizeof(l));
		if (n < 0 || (total += n) > HEAD_MAX) { hang_up(); r->err = "The site did not answer properly"; return -1; }
		if (!n) { if (r->status / 100 != 1) break; if (line(l, sizeof(l)) < 12) { hang_up(); r->err = "The site did not answer properly"; return -1; } r->status = atoi(l + 9); continue; }
		char *v = strchr(l, ':');
		if (!v) continue;
		*v++ = 0; while (*v == ' ' || *v == '\t') v++;
		if (!strcasecmp(l, "content-length")) length = strtoll(v, NULL, 10);
		else if (!strcasecmp(l, "transfer-encoding")) chunked = !!strcasestr(v, "chunked");
		else if (!strcasecmp(l, "connection")) { if (strcasestr(v, "close")) keep = 0; }
		else if (!strcasecmp(l, "content-type")) snprintf(r->type, sizeof(r->type), "%.*s", (int)sizeof(r->type) - 1, v);
		else if (!strcasecmp(l, "location")) snprintf(go, gomax, "%s", v);
		else if (!strcasecmp(l, "content-encoding") && strcasecmp(v, "identity")) { hang_up(); r->err = "The site sent something this browser cannot unpack"; return -1; }
	}
	if (r->status == 204 || r->status == 304) length = 0, chunked = 0;
	if (!strncasecmp(r->type, "video/", 6) || strcasestr(r->type, "mpegurl")) { hang_up(); return 0; }     /* it is for the TV: not fetched here */
	if (chunked) {
		for (bad = 0; !bad; ) {
			if (line(l, sizeof(l)) < 1) { bad = -1; break; }
			char *e; long long k = strtoll(l, &e, 16);
			if (e == l || k < 0) { bad = -1; break; }
			if (!k) { while ((n = line(l, sizeof(l))) > 0) ; if (n < 0) keep = 0; break; }
			bad = body(r, &cap, k, max);
			if (!bad && line(l, sizeof(l))) bad = -1;
		}
	} else { if (length < 0) { keep = 0; length = -1; } bad = body(r, &cap, length, max); }
	if (bad || !keep) hang_up();
	if (bad < 0 && !r->len) { r->err = "The connection was lost"; return -1; }     /* half a page is better than none */
	if (r->body) r->body[r->len] = 0; else r->body = calloc(1, 1);
	return 0;
}
int bz_get(const char *url, size_t max, bz_stop stop, void *arg, bz_reply *r)
{
	static char go[8192];
	memset(r, 0, sizeof(*r));
	K.stop = stop; K.arg = arg;
	if (!(r->url = bz_resolve(NULL, url))) { r->err = "That address is not right"; return -1; }
	for (int hops = 0; hops < 10; hops++) {
		int e = once(r->url, max, r, go, sizeof(go));
		if (e == -2) e = once(r->url, max, r, go, sizeof(go));
		if (stop && stop(arg)) { hang_up(); r->err = "Stopped"; return -1; }
		if (e) { if (!r->err) r->err = "The site did not answer"; return -1; }
		if (r->status / 100 != 3 || !go[0]) return 0;
		char *to = bz_resolve(r->url, go);
		if (!to) { r->err = "The site sent us somewhere this browser cannot go"; return -1; }
		free(r->url); r->url = to; free(r->body); r->body = NULL; r->len = 0;
	}
	r->err = "The site keeps sending us around in circles";
	return -1;
}
void bz_reply_free(bz_reply *r) { free(r->body); free(r->url); memset(r, 0, sizeof(*r)); }
