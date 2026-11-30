#!/bin/sh
# Downloads libpng and zlib into third_party/ for the freetype2.library
# PNG test build (aatextlib: make PNG=1).
set -e
PNG_VER=1.6.59
PNG_SHA256=2540302a1844ad2b2b501977abecfa850f265f97b78f065a712ab4074a89f5b5
ZLIB_VER=1.4
ZLIB_SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584
cd "$(dirname "$0")/.."
mkdir -p third_party
cd third_party
if [ ! -d libpng-$PNG_VER ]; then
    curl -sL -o libpng.tar.gz https://github.com/pnggroup/libpng/archive/refs/tags/v$PNG_VER.tar.gz
    echo "$PNG_SHA256  libpng.tar.gz" | sha256sum -c -
    tar xzf libpng.tar.gz && rm libpng.tar.gz
fi
if [ ! -d zlib-$ZLIB_VER ]; then
    curl -sL -o zlib.tar.gz https://github.com/madler/zlib/releases/download/v$ZLIB_VER/zlib-$ZLIB_VER.tar.gz
    echo "$ZLIB_SHA256  zlib.tar.gz" | sha256sum -c -
    tar xzf zlib.tar.gz && rm zlib.tar.gz
fi
