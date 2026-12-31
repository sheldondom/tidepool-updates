"""Answers mDNS questions for AirPlay like three devices would: a TV, a TV that leaves out all but its name, and a speaker."""
import socket, struct
def name(*l): return b"".join(bytes([len(x)]) + x for x in l) + b"\0"
SVC = (b"_airplay", b"_tcp", b"local")
def rr(n, t, d): return n + struct.pack(">HHIH", t, 0x8001 if t != 12 else 1, 10, len(d)) + d
def txt(*k): return b"".join(bytes([len(x)]) + x for x in k)
def dev(n, host, port, ip, *k):
    full = name(n, *SVC)
    return full, {12: rr(name(*SVC), 12, bytes([len(n)]) + n + b"\xc0\x0c"), 33: rr(full, 33, struct.pack(">HHH", 0, 0, port) + name(host, b"local")), 16: rr(full, 16, txt(*k)), 1: rr(name(host, b"local"), 1, socket.inet_aton(ip))}
TV = dev(b"Bed.room TV", b"bed", 7000, "127.0.0.9", b"deviceid=AA:BB:CC:00:11:22", b"features=0x1,0x10040", b"flags=0x204")
DEN = dev(b"Den", b"den", 7001, "127.0.0.8", b"deviceid=AA:BB:CC:00:11:23", b"features=0x1", b"flags=0x4")
SPK = dev(b"Speaker", b"spk", 7002, "127.0.0.7", b"features=0x200")
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("", 5353))
s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, struct.pack("4s4s", socket.inet_aton("224.0.0.251"), socket.inet_aton("0.0.0.0")))
while True:
    q, a = s.recvfrom(2000)
    if q[2] & 0x80: continue
    def send(*r): s.sendto(q[:2] + b"\x84\0" + struct.pack(">HHHH", 1, 1, 0, len(r) - 1) + q[12:] + b"".join(r), a)
    t = q[-3]
    if t == 12:
        send(TV[1][12], TV[1][33], TV[1][16], TV[1][1]); send(DEN[1][12]); send(SPK[1][12], SPK[1][33], SPK[1][16])
        s.sendto(b"\0\0\x84\0\0\1\xff\xff\0\0\0\0\xc0\x0c\0\0", a)      # rubbish
    elif q[12:-4] == DEN[0]: send(DEN[1][t])
