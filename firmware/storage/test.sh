#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

: "${CC:=clang}"
check_c() { "$CC" -std=c11 -Werror -Wall -Wextra -fsanitize=address,undefined -g -O1 "$@"; }
check_c -Istorage/tests storage/journal.c storage/tests/journal_test.c -o "$work/journal-test"
"$work/journal-test"
check_c -DENERGY_TEST service/energy_log.c service/test_energy.c -o "$work/energy-test"
"$work/energy-test"
for mode in -DSOLIS_DEV_SLOT=1 -DFACTORY;do
    check_c -Istorage/tests -Iservice -DARCHIVE_TEST -DENERGY_TEST "$mode" \
      storage/journal.c storage/worker.c storage/tests/worker_test.c service/energy_log.c service/incidents.c -o "$work/worker-test"
    "$work/worker-test"
done
