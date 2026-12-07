#!/bin/sh
# package_sd.sh -- assemble SD_CARD/ (and SD_CARD.zip) for a test on a Switch.
#
#   tools/package_sd.sh [path/to/your.apk]
#
# Builds the wrapper and the launcher, then lays out what goes on the card:
#   SD_CARD/switch/abseasons_nx/abseasons_nx.nro
#   SD_CARD/switch/abseasons_nx/<your APK> (only if an APK path is given: your
#                                        own copy, under its own name)
#   SD_CARD/README_FIRST.txt
# The ExeFS override is not included: the launcher writes it for whichever
# sphaira forwarder it is started from.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
cd "$HERE"
./build.sh
launcher/build.sh
rm -rf SD_CARD SD_CARD.zip
mkdir -p SD_CARD/switch/abseasons_nx
cp launcher/abseasons_nx.nro SD_CARD/switch/abseasons_nx/
cp tools/README_FIRST.txt SD_CARD/
if [ -n "$1" ]; then
  cp -p "$1" "SD_CARD/switch/abseasons_nx/$(basename "$1")"
fi
(cd SD_CARD && zip -qr ../SD_CARD.zip .)
echo "build $(cat abseasons_nx.build): SD_CARD/ and SD_CARD.zip ready"
