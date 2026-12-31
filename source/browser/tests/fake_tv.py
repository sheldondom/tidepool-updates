"""An AirPlay TV for tests, on top of pyatv's own server code (pip install pyatv). It does what pyatv's test device leaves out:
the session after pairing is really encrypted, and there is an event line.   fake_tv.py PORT v1|v2pin|v2open"""
import asyncio, plistlib, sys
from pyatv.auth.hap_session import HAPSession
from pyatv.auth.hap_srp import hkdf_expand
from pyatv.protocols.airplay.server_auth import AirPlayServerAuth
from pyatv.support.http import BasicHttpServer, HttpResponse, format_request, HttpRequest

MODE = sys.argv[2]
known = set()

def log(*a): print(*a, flush=True)

class Tv(AirPlayServerAuth):
    def __init__(self):
        super().__init__("Fake", pin=4321)
        self.wire = None; self.playing = None; self.polls = 0; self.rate = 1; self.setup = False
        for m, p, f in (("SETUP", "^rtsp", self.on_setup), ("RECORD", "^rtsp", self.ok), ("POST", "^/play$", self.on_play), ("GET", "^/playback-info", self.info),
                        ("POST", "^/rate", self.on_rate), ("POST", "^/stop", self.ok), ("POST", "^/feedback", self.ok), ("PUT", "^/setProperty", self.ok)):
            self.add_route(m, p, f)

    def reply(self, q, code=200, body=b"", kind="application/x-apple-binary-plist"):
        return HttpResponse(q.protocol, q.version, code, "OK", {"CSeq": q.headers.get("CSeq", "1"), "Content-Type": kind}, body)

    def ok(self, q): log(q.method, q.path.split("?")[0] if q.path[0] == "/" else "rtsp"); return self.reply(q)

    def enable_encryption(self, out, inp): self.wire.pending = (out, inp)

    def closed(self, q): return MODE != "v1" and not self.wire.session

    def on_setup(self, q):
        if self.closed(q): log("SETUP in the clear"); return self.reply(q, 403)
        b = plistlib.loads(q.body); log("SETUP", b["name"], b["timingProtocol"], b["isMultiSelectAirPlay"]); self.setup = True
        asyncio.ensure_future(clock(b["timingPort"]))
        ready = asyncio.get_event_loop().create_future()
        async def go():
            s = await asyncio.start_server(self.event, "127.0.0.1", 0); ready.set_result(s.sockets[0].getsockname()[1])
        t = asyncio.ensure_future(go())
        async def later():
            await t
            # more keys than 14, as an Apple TV sends: the count is then written in another way
            return self.reply(q, body=plistlib.dumps({**{f"k{i}": i for i in range(20)}, "eventPort": ready.result()}, fmt=plistlib.FMT_BINARY))
        return asyncio.ensure_future(later())

    async def event(self, r, w):
        s = HAPSession(); s.enable(hkdf_expand("Events-Salt", "Events-Write-Encryption-Key", self.shared_key), hkdf_expand("Events-Salt", "Events-Read-Encryption-Key", self.shared_key))
        w.write(s.encrypt(b"POST /command RTSP/1.0\r\nCSeq: 7\r\nContent-Length: 1500\r\n\r\n" + b"x" * 1500))
        d = b""
        while b"\r\n\r\n" not in d:
            k = await r.read(4096)
            if not k: log("event line closed"); return
            d += s.decrypt(k)
        log("event answered", d.split(b"\r\n")[0].decode(), b"CSeq: 7" in d)

    def on_play(self, q):
        if self.closed(q) or (MODE != "v1" and not self.setup): return self.reply(q, 403)
        b = plistlib.loads(q.body); log("PLAY", b["Content-Location"], b.get("Start-Position-Seconds", b.get("Start-Position"))); self.playing = b["Content-Location"]
        return self.reply(q)

    def on_rate(self, q): self.rate = float(q.path.split("=")[1]); log("RATE", self.rate); return self.reply(q)

    def info(self, q):
        self.polls += 1
        d = {"readyToPlay": False}
        if "broken" in self.playing: d = {"error": {"code": -1, "domain": "x"}}
        elif "short" in self.playing and self.polls > 2: pass
        elif self.polls > 1: d = {"duration": 90.5, "position": 1.5 * self.polls, "rate": self.rate, **{f"k{i}": "x" * 20 for i in range(20)}}
        return self.reply(q, body=plistlib.dumps(d, fmt=plistlib.FMT_XML if MODE == "v1" else plistlib.FMT_BINARY))

class Wire(BasicHttpServer):
    def __init__(self):
        super().__init__(Tv()); self.handler.wire = self; self.session = None; self.pending = None
    def process_received(self, d): return self.session.decrypt(d) if self.session else d
    def _send_response(self, resp):
        super()._send_response(resp)
        if self.pending: self.session = HAPSession(); self.session.enable(*self.pending); self.pending = None; log("encrypted from here")
    def process_sent(self, d): return self.session.encrypt(d) if self.session else d
    def connection_lost(self, exc): log("hung up")

class Clock(asyncio.DatagramProtocol):
    def datagram_received(self, d, a): log("clock", len(d), d[1] == 0xd3, d[8:16] == b"ABCDEFGH")
async def clock(port):
    t, _ = await asyncio.get_event_loop().create_datagram_endpoint(Clock, remote_addr=("127.0.0.1", port))
    t.sendto(b"\x80\xd2\0\7" + bytes(20) + b"ABCDEFGH")

async def main():
    s = await asyncio.get_event_loop().create_server(Wire, "127.0.0.1", int(sys.argv[1]))
    log("up"); await s.serve_forever()
asyncio.run(main())
