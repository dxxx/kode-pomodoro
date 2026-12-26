#!/usr/bin/env bash
# Host test of the session log and statistics (no Dot needed).
set -euo pipefail
cd "$(dirname "$0")"; t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
gcc -std=gnu17 -Wall -Wextra -Ifake -I../main test_store.c ../main/pomo_store.c -o "$t/t"
"$t/t" "$t"
