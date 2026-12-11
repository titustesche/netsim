#!/bin/sh
# Build everything and run the test suites. Usage: ./bt.sh [ctest args]
set -e
QT_TOOLS="${QT_TOOLS:-$HOME/Qt/Tools}"
"$QT_TOOLS/CMake/CMake.app/Contents/bin/cmake" --build build/dev 2>&1 | grep -E "error|warning: unused|FAILED|ninja: build stopped" -A6 | head -60 || true
"$QT_TOOLS/CMake/CMake.app/Contents/bin/cmake" --build build/dev >/dev/null 2>&1
# The local deny-list for the Packet Tracer privacy gate (gitignored; tools/pt/README.md).
[ -f build/private-strings.txt ] && export NETSIM_PRIVATE_STRINGS="$PWD/build/private-strings.txt"
cd build/dev && "$QT_TOOLS/CMake/CMake.app/Contents/bin/ctest" --output-on-failure "$@" 2>&1 | tail -40
