#!/bin/sh
# Turns ca.pem (Mozilla's list of certificate authorities, MPL-2.0, as the certifi package has it) into bz_ca.c.
cd "$(dirname "$0")" || exit 1
{ echo '/* made by make-ca.sh from ca.pem */'; echo 'const unsigned char bz_ca_pem[] = {'; od -An -v -tu1 ca.pem | sed 's/  */,/g; s/^,//; s/$/,/'; echo '0};'; echo 'const unsigned bz_ca_pem_len = sizeof(bz_ca_pem);'; } > "${1:-bz_ca.c}"
