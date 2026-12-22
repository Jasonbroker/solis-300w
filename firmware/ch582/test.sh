#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
flags=(-std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined)
if [[ $(uname) == Darwin ]]; then flags+=(-isystem "$(xcrun --show-sdk-path)/usr/include/c++/v1"); fi
clang++ "${flags[@]}" tests.cpp -o build/test
build/test
clang++ "${flags[@]}" -DSEALED_SCALE=3 -DSEALED_CELLS=3 tests.cpp -o build/test-sealed
build/test-sealed
clang++ "${flags[@]}" test_ant.cpp -o build/test-ant
build/test-ant
clang++ "${flags[@]}" test_lian.cpp -o build/test-lian
build/test-lian

clang++ "${flags[@]}" test_settings.cpp -o build/test-settings
build/test-settings
