#!/bin/bash
# The tests that need another side: a small web site, one with certificates, and pretended TVs.   run.sh OUT PYTHON   (OUT from build-pc.sh; PYTHON has pyatv and srptools==1.0.1)
O=$(realpath "$1"); PY=$2; cd "$(dirname "$0")" || exit 1; T=$(mktemp -d); trap 'kill $(jobs -p) 2>/dev/null; rm -rf $T' EXIT
fail=0
want() { if grep -qF -- "$2" "$3"; then echo "ok   $1"; else echo "FAIL $1: no \"$2\" in:"; tail -4 "$3" | cut -c1-150 | sed 's/^/       /'; fail=1; fi; }
cd $T
openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.crt -days 2 -subj /CN=TestCA 2>/dev/null
crt() { openssl req -newkey rsa:2048 -nodes -keyout $1.key -out $1.csr -subj /CN=$2 2>/dev/null; echo "subjectAltName=DNS:$2" > $1.ext; openssl x509 -req -in $1.csr -CA ca.crt -CAkey ca.key -CAcreateserial -days 2 -extfile $1.ext -out $1.crt 2>/dev/null; }
crt good localhost; crt bad other.example
$PY $OLDPWD/web.py 8071 > web.log 2>&1 &
$PY $OLDPWD/web.py 8072 good >> web.log 2>&1 & $PY $OLDPWD/web.py 8073 bad >> web.log 2>&1 &
for m in v1:7071 v2pin:7072 v2open:7073 v2pin:7074 v2pin:7075; do $PY $OLDPWD/fake_tv.py ${m#*:} ${m%:*} > tv${m#*:}.log 2>&1 & done
for i in $(seq 50); do sleep 0.2; [ "$(cat tv*.log | grep -c '^up')" = 5 ] && [ "$(grep -c '^up' web.log)" = 3 ] && break; done
G="$O/test_core get"
$G http://localhost:8071/hello > 1; want "a page, on a kept connection" "0 200 5 text/html" 1
$G http://localhost:8071/chunked > 2; want "in pieces" "0 200 11 text/html" 2
$G http://localhost:8071/away > 3; want "sent elsewhere" "http://localhost:8071/hello" 3
$G http://localhost:8071/circle > 4; want "in circles" "circles" 4
$G https://localhost:8072/hello ca.crt > 5; want "secure" "0 200 5 text/html" 5
$G https://localhost:8073/hello ca.crt > 6; want "another site's certificate" "could not be trusted" 6
$G https://localhost:8072/hello > 7; want "an unknown authority" "could not be trusted" 7
$G http://localhost:8071/huge > 8; want "too much is cut" "0 200 1048576" 8
$G http://localhost:1/ > 9; want "nobody there" "did not answer" 9
C="$O/test_core cast 127.0.0.1"; V2=0x1004000000001; PIN=0x204
$C 7071 0x1 0 0 "" http://h/a.mp4 > a & $C 7072 $V2 $PIN 4321 $T/pair http://h/b.mp4 > b & $C 7073 $V2 0 0 "" http://h/short.mp4 > c & $C 7074 $V2 $PIN 1111 $T/pair2 http://h/d.mp4 > d & e=$!
$C 7075 $V2 $PIN 4321 $T/pair3 http://h/broken.mp4 > e & wait %9 %10 %11 %12 %13 2>/dev/null
want "old TV plays" "playing" a; want "old TV is asked to play" "PLAY http://h/a.mp4 0" tv7071.log; want "old TV stops" "POST /stop" tv7071.log
want "PIN is asked for" "pin " b; want "plays after pairing" "/90.5" b; want "pauses" "RATE 0.0" tv7072.log; want "the line is encrypted" "encrypted from here" tv7072.log
want "event line" "event answered RTSP/1.0 200 OK True" tv7072.log; want "clock line" "clock 32 True True" tv7072.log; want "stops" "POST /stop" tv7072.log
want "without a PIN" "ended" c; want "wrong PIN" "Was the code right?" d; want "a video it cannot play" "cannot play this" e
[ "$(stat -c %a pair)" = 600 ] && echo "ok   pairings are private" || { echo "FAIL pairings are private"; fail=1; }
$C 7072 $V2 $PIN 0 $T/pair http://h/short2.mp4 > f; want "the second time" "playing" f
grep -q "^pin" f && { echo "FAIL the PIN was asked for again"; fail=1; } || echo "ok   no PIN the second time"
sed 's/ [^ ]*$/ someone-else/' pair > pair4; $C 7072 $V2 $PIN 4321 $T/pair4 http://h/short3.mp4 > g; want "a TV that forgot us pairs again" "pin " g; want "and plays" "playing" g
$PY $OLDPWD/fake_mdns.py > mdns.log 2>&1 & sleep 0.7
$O/test_core find > h; want "finds a TV" "Bed.room TV|AA:BB:CC:00:11:22|127.0.0.9:7000|1004000000001|204" h; want "and one that tells little at first" "Den|" h
grep -q Speaker h && { echo "FAIL a speaker is not a TV"; fail=1; } || echo "ok   a speaker is not a TV"
exit $fail
