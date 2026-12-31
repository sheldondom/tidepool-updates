#!/bin/sh
# Builds FFmpeg's audio decoders (LGPL 2.1+) for the iPod and for the PC tests, both at once, into player/build/ff-{ipod,pc}.
cd "$(dirname "$0")/.." || exit 1
C="--disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect --disable-avdevice --disable-avfilter --disable-swscale --disable-debug --disable-shared --enable-static --enable-pic
 --enable-protocol=file --enable-demuxer=mp3,aac,mov,ogg,flac,wav --enable-parser=mpegaudio,aac,flac,vorbis,opus --enable-decoder=mp3float,aac,alac,vorbis,opus,flac,pcm_s16le,pcm_s24le,pcm_s32le,pcm_u8,pcm_f32le"
one() { n=$1; shift; mkdir -p player/build/ff-$n; podman run --rm --network none --security-opt label=disable -v "$PWD":/w -w /w/player/build/ff-$n tidepool-build sh -c '../../../src/ffmpeg/ffmpeg-7.1.2/configure "$@" && make -s -j3' x $C "$@" > player/build/ff-$n.log 2>&1; r=$?; echo "ff-$n: exit $r"; return $r; }
one ipod --enable-cross-compile --cross-prefix=/w/tc/x/bin/arm-buildroot-linux-musleabihf- --arch=arm --cpu=arm1176jzf-s --target-os=linux --disable-neon --enable-vfp --enable-armv6 --extra-cflags="-marm -mfpu=vfpv2 -mfloat-abi=hard" & a=$!
one pc --disable-x86asm & b=$!
wait $a; x=$?; wait $b && [ $x = 0 ]
