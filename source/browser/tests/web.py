"""A small web site for tests.   web.py PORT [CERTIFICATE NAME]"""
import http.server, os, ssl, struct, sys, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
def png(w, h):
    raw = b"".join(b"\0" + b"".join(bytes((x * 255 // w, y * 255 // h, 160)) for x in range(w)) for y in range(h))
    c = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b"")
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def send(self, b, t="text/html; charset=utf-8", code=200, **h):
        self.send_response(code); self.send_header("Content-Type", t); self.send_header("Content-Length", str(len(b)))
        for k, v in h.items(): self.send_header(k, v)
        self.end_headers()
        try: self.wfile.write(b)
        except OSError: self.close_connection = True
    def do_GET(self):
        p = self.path
        if p == "/hello": self.send(b"hello")
        elif p == "/away": self.send(b"", code=302, Location="../x/../hello")
        elif p == "/circle": self.send(b"", code=302, Location="/circle")
        elif p == "/huge": self.send(b"x" * (3 << 20))
        elif p == "/chunked":
            self.send_response(200); self.send_header("Content-Type", "text/html"); self.send_header("Transfer-Encoding", "chunked"); self.end_headers()
            self.wfile.write(b"5\r\nhello\r\n6;x=y\r\n world\r\n0\r\nA: b\r\n\r\n")
        elif p == "/photo.png": self.send(png(800, 450), "image/png")
        elif p.startswith("/search?"): self.send(b"<title>Results</title><h1>Results</h1><p>You asked: " + p.encode() + b"<p><a href=/>Back to the start</a>")
        elif p == "/": self.send(open(os.path.join(HERE, "page.html"), "rb").read())
        else: self.send(b"<h1>Not found</h1><p>Nothing lives here.", code=404)
class S(http.server.ThreadingHTTPServer): daemon_threads = True; request_queue_size = 32
s = S(("127.0.0.1", int(sys.argv[1])), H)
if len(sys.argv) > 2:
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(sys.argv[2] + ".crt", sys.argv[2] + ".key"); s.socket = c.wrap_socket(s.socket, server_side=True)
print("up", flush=True); s.serve_forever()
