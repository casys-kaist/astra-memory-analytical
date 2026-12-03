#!/bin/bash
# Build and run the PIM queue regression tests against an ASTRA-Sim checkout.
#
#   tests/run_tests.sh [ASTRA_SIM_ROOT]
#
# ASTRA_SIM_ROOT defaults to the astra-sim checkout this backend is a submodule
# of (extern/memory_backend/analytical). Only a C++17 compiler is needed: the
# tests replace ASTRA-Sim's Sys with tests/stub/astra-sim/system/Sys.hh.

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${1:-$HERE/../../../..}" && pwd)"
CXX="${CXX:-g++}"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

# _GLIBCXX_ASSERTIONS turns an out-of-range queue index into an abort instead
# of silent memory corruption.
"$CXX" -std=c++17 -O1 -g -Wall -D_GLIBCXX_ASSERTIONS \
    -I"$HERE/stub" -I"$ROOT" -I"$ROOT/extern/helper" \
    "$HERE/test_pim_queues.cc" \
    "$HERE/../AnalyticalMemory.cc" \
    "$ROOT/astra-sim/system/WorkloadLayerHandlerData.cc" \
    "$ROOT/astra-sim/system/BasicEventHandlerData.cc" \
    -o "$OUT/test_pim_queues"

status=0
"$OUT/test_pim_queues" || status=1

for which in channel-out-of-range device-out-of-range no-pim-queues; do
    if "$OUT/test_pim_queues" --invalid "$which" > /dev/null 2> "$OUT/err"; then
        echo "FAIL invalid/$which: accepted"
        status=1
    elif grep -q "Invalid PIM queue" "$OUT/err"; then
        echo "PASS invalid/$which"
    else
        echo "FAIL invalid/$which: exited without the expected error ($(tail -1 "$OUT/err"))"
        status=1
    fi
done

exit $status
