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

mono=$(python3 ../mono_source.py)
clang -fsanitize=address,undefined -c "$mono/monocypher.c" -o build/test-mono.o
clang++ "${flags[@]}" -I"$mono" test_settings.cpp build/test-mono.o -o build/test-settings
build/test-settings
clang++ "${flags[@]}" test_ant_receiver.cpp -o build/test-ant-receiver
build/test-ant-receiver
