#!/usr/bin/env sh
set -eu

MOSAIC=${MOSAIC:-mosaic}
cd "$(dirname "$0")/.."

find packages tests -name '*.mos' -print0 | xargs -0 "$MOSAIC" fmt --check
"$MOSAIC" test "$@"
