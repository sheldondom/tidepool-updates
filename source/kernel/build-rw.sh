#!/bin/bash
# Builds the kernel in the tidepool-kernel container (podman build -t tidepool-kernel kernel/), without network. Run apply.sh first. Output: src/kbuild/o-rw
set -euo pipefail
cd "$(dirname "$0")/.."; mkdir -p src/kbuild/o-rw ui/build/ccache
exec podman run --rm --network none --security-opt label=disable -v "$PWD":/w -w /w/src/linux-full -e CCACHE_DIR=/w/ui/build/ccache -e KBUILD_BUILD_USER=tidepool -e KBUILD_BUILD_HOST=pc tidepool-kernel bash -o pipefail -ec '
X=/w/tc/x/bin/arm-buildroot-linux-musleabihf-; O=/w/src/kbuild/o-rw; M="make -s O=$O ARCH=arm CROSS_COMPILE=$X"
$M apple_n72_defconfig; scripts/config --file $O/.config -d BLK_DEV_N72_NAND_RDONLY -d BLK_DEV_N72_NAND_DEBUG -d LOCALVERSION_AUTO --set-str LOCALVERSION -tidepool-rw
$M olddefconfig; grep -E "N72_NAND|KEXEC=|HFSPLUS_FS=" $O/.config
nice make -s -j3 O=$O ARCH=arm CROSS_COMPILE=$X zImage dtbs 2>&1 | tail -40
ls -la $O/arch/arm/boot/zImage $O/arch/arm/boot/dts/samsung/s5l8720-n72.dtb'
