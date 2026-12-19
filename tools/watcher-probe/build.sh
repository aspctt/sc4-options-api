#!/usr/bin/env bash
#
# Builds the watcher probes with MinGW. For docs/mod-options.md 9, step 3:
#   SC4WatcherProbeA.dll  always on; creates a file in its folder as the game shuts down
#   SC4WatcherProbeB.dll  switched off in its ini; switched on in place mid-session
#   SC4WatcherProbeC.dll  switched off in its ini; switched on in place before shutdown
#
# For step 5 (Step5-Plugins.ps1 stages them; the checks are in
# external-files/phase3-research/work/step5-ingame-checklist.md):
#   SC4Step5ProbeOn.dll   a GZCOM probe with no ini, so it loads; logs its OnStart
#   SC4Step5ProbeOff.dll  a GZCOM probe shipped with SC4Step5ProbeOff.ini saying
#                         [Admin] Enabled=false, so it does not load until switched on
#   SC4Step5Plain.dll     a plain DLL without the GZDllGetGZCOMDirector export
#   SC4Step5Failing.dll   a plain DLL whose DllMain returns FALSE, so it never loads
#
# Needs the MinGW compiler on PATH, as tools/build-mingw.sh does. Output in
# tools/watcher-probe/build/, which .gitignore's build/ keeps out of git.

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

# A DLL that is no GZCOM plugin: without gzcom-dll's sources it has no director export, and
# with failsToLoad its DllMain refuses the load
build_plain_probe() {
	local name="$1" failsToLoad="$2"
	"$compiler" -std=c++20 -O2 -Wall -Wextra -shared -o "$output/$name.dll" \
		-DPLAIN_PROBE_FAILS_TO_LOAD="$failsToLoad" \
		"$here/PlainProbe.cpp" \
		-static -static-libgcc -static-libstdc++
	echo "watcher-probe: $output/$name.dll"
}

build_probe SC4WatcherProbeA 0x7E31C4A9 1
build_probe SC4WatcherProbeB 0x1D9A55F3 0
build_probe SC4WatcherProbeC 0x5B07E2C8 0

# Step 5's director IDs were drawn on 2026-12-17 and found nowhere in this repository (its
# external-files included), scvk or gzcom-dll
build_probe SC4Step5ProbeOn 0x0D8CB998 0
build_probe SC4Step5ProbeOff 0x41D3EE33 0
build_plain_probe SC4Step5Plain 0
build_plain_probe SC4Step5Failing 1

# SC4Step5ProbeOff's ini, shipped beside it as a mod's own would be, CRLF as Notepad writes.
# The comment stays put through every switch, showing that only the Enabled line is
# rewritten. It sits below Enabled and is long, so the torn write of the checklist (the
# first half of the new bytes over the old) already holds the new Enabled line and reads as
# switched: with the switch at the end of the file, a torn file would look unchanged.
printf '[Admin]\r\nEnabled=false\r\n; SC4Step5ProbeOff, a test DLL from tools/watcher-probe in SC4 Options API.\r\n; This comment stays below Enabled, so a write torn halfway holds the new Enabled line.\r\n' > "$output/SC4Step5ProbeOff.ini"
echo "watcher-probe: $output/SC4Step5ProbeOff.ini"
