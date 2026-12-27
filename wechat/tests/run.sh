#!/bin/sh
set -eu
cd "$(dirname "$0")"
fw=../../firmware
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
set --
if [ "$(uname)" = Darwin ]; then set -- -isystem "$(xcrun --show-sdk-path)/usr/include/c++/v1"; fi
c++ "$@" -std=c++17 -Wall -Wextra -Werror -I"$fw/src" -I"$fw/service" -I"$fw/ch582" fixture.cpp -o "$tmp/fixture"
"$tmp/fixture" >"$tmp/frames"
node test.js "$tmp/frames"
node permissions.js
node c3.js
node ch582.js
node control.js
