#!/bin/sh
# Builds n72-player for the iPod (static) and for the PC tests. Run build-ffmpeg.sh once before.
cd "$(dirname "$0")/.." || exit 1
exec podman run --rm --network none --security-opt label=disable -v "$PWD":/w -w /w/player tidepool-build sh -ec '
X=/w/tc/x/bin/arm-buildroot-linux-musleabihf-; S=/w/src/ffmpeg/ffmpeg-7.1.2
one() { cc=$1; b=$2; shift 2; $cc -O2 -Wall -Wextra "$@" -I$S -I$b player.c -o $b/n72-player.new $b/libavformat/libavformat.a $b/libavcodec/libavcodec.a $b/libswresample/libswresample.a $b/libavutil/libavutil.a -lm -lpthread; }
one gcc build/ff-pc & p=$!
one ${X}gcc build/ff-ipod -static -Wl,--gc-sections -marm -mcpu=arm1176jzf-s -mfpu=vfpv2 -mfloat-abi=hard
wait $p
${X}strip build/ff-ipod/n72-player.new
for b in pc ipod; do mv build/ff-$b/n72-player.new build/n72-player-$b; done'
