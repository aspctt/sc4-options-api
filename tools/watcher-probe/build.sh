#!/usr/bin/env bash
#
# Builds the three watcher probes with MinGW (docs/mod-options.md 9, step 3):
#   SC4WatcherProbeA.dll  always on; creates a file in its folder as the game shuts down
#   SC4WatcherProbeB.dll  switched off in its ini; switched on in place mid-session
#   SC4WatcherProbeC.dll  switched off in its ini; switched on in place before shutdown
#
# Needs the MinGW compiler on PATH, as tools/build-mingw.sh does. Output in
# tools/watcher-probe/build/.

set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repository="$(cd "$here/../.." && pwd)"
output="$here/build"
compiler="${CXX_MINGW:-g++}"

mkdir -p "$output"

# The director IDs were drawn at random, so no installed plugin shares them
build_probe() {
	local name="$1" directorId="$2" createsAtShutdown="$3"
	"$compiler" -std=c++20 -O2 -shared -o "$output/$name.dll" \
		-DWATCHER_PROBE_DIRECTOR_ID="$directorId" -DWATCHER_PROBE_CREATES_AT_SHUTDOWN="$createsAtShutdown" \
		-I"$repository/vendor/include" \
		"$here/WatcherProbe.cpp" "$repository/vendor/src/cRZCOMDllDirector.cpp" "$repository/vendor/src/cRZBaseString.cpp" \
		-static -static-libgcc -static-libstdc++
	echo "watcher-probe: $output/$name.dll"
}

build_probe SC4WatcherProbeA 0x7E31C4A9 1
build_probe SC4WatcherProbeB 0x1D9A55F3 0
build_probe SC4WatcherProbeC 0x5B07E2C8 0
