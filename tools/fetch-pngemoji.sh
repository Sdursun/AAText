#!/bin/sh
# Downloads the PNG colour emoji fonts that freetype2.lha ships into
# third_party/pngemoji/:
#   Noto Color Emoji (CBDT), SIL Open Font License 1.1, Google
#   OpenMoji 17.0.0 (CBDT, and sbix for testing), CC BY-SA 4.0, HfG Gmuend
set -e
NOTO_TAG=v2026-09-24-unicode18_0
NOTO_SHA256=15671215ab769fdc7162a045d56fd7d7e477c51b04e6b3c761d914d8fdd6cc44
OM_VER=17.0.0
OM_SHA256=1de61d8dcb38d0bebbdd13c7057a65f5d957ead36ce4b61bd635f84e6f3cadba
cd "$(dirname "$0")/.."
mkdir -p third_party/pngemoji
cd third_party/pngemoji
[ -f NotoColorEmoji.ttf ] && [ -f OpenMoji-color-cbdt.ttf ] && {
    echo "PNG emoji fonts already present"; exit 0; }
curl -sL -o NotoColorEmoji.ttf \
    https://raw.githubusercontent.com/googlefonts/noto-emoji/$NOTO_TAG/2D/fonts/NotoColorEmoji.ttf
echo "$NOTO_SHA256  NotoColorEmoji.ttf" | sha256sum -c -
curl -sL -o NotoColorEmoji.LICENSE.txt \
    https://raw.githubusercontent.com/googlefonts/noto-emoji/$NOTO_TAG/2D/fonts/LICENSE
curl -sL -o openmoji-font.zip \
    https://github.com/hfg-gmuend/openmoji/releases/download/$OM_VER/openmoji-font.zip
echo "$OM_SHA256  openmoji-font.zip" | sha256sum -c -
unzip -jo openmoji-font.zip OpenMoji-color-cbdt/OpenMoji-color-cbdt.ttf \
    OpenMoji-color-sbix/OpenMoji-color-sbix.ttf
rm openmoji-font.zip
curl -sL -o OpenMoji.LICENSE.txt \
    https://raw.githubusercontent.com/hfg-gmuend/openmoji/$OM_VER/LICENSE.txt
