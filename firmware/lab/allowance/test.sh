#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../service"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=(-std=c11 -Wall -Wextra -Wpedantic -Werror -g -O1
       -fno-omit-frame-pointer -fno-sanitize-recover=all -fsanitize=address,undefined)
check() {
    local test_name="$1"
    shift
    "${CC:-clang}" "${flags[@]}" "$@" -o "$work/$test_name"
    "$work/$test_name"
}
check allowance -Wconversion -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
      port_allowance.c test_port_allowance.c
check journal -DENERGY_TEST energy_log.c test_energy.c
shared=(-DENERGY_TEST -DSOLIS_PORT_ALLOWANCE energy_log.c port_allowance.c)
check journal-with-reminders "${shared[@]}" test_energy.c
check sessions "${shared[@]}" test_allowance_session.c
