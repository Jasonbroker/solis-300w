#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags=(-std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined)
if [[ $(uname) == Darwin ]]; then
    flags+=(-isystem "$(xcrun --show-sdk-path)/usr/include/c++/v1")
fi
"${CXX:-c++}" "${flags[@]}" -I../ch582 test_cdg.cpp -o "$tmp/test_cdg"
"$tmp/test_cdg"
