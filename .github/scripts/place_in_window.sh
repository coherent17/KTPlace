#!/usr/bin/env bash
# place_in_window.sh <work dir> <program> [<argument>...]
# Opens the window on ibm01 and succeeds when it has placed the design within two minutes.
set -euo pipefail
set -m # the window and what it was started with are one process group, and end together

work=$1
shift
"$@" --gui benchmark/bookshelf/ICCAD04/ibm01 -w "$work" > window.log 2>&1 &
window=$!
for _ in $(seq 1 120); do
    grep -qs 'Placement completed successfully\|fatal' "$work/ktplace.log" && break
    jobs %1 &> /dev/null || break
    sleep 1
done
cat window.log
kill -- "-$window" || true
grep -q 'Placement completed successfully' "$work/ktplace.log"
