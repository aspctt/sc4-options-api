#!/usr/bin/env bash
#
# Builds the unit tests in tests/ with the MinGW-w64 cross compiler, and runs them where
# Windows programs run.
#
# The same tests tools/run-tests.ps1 builds with Visual Studio: the plugin's parts that make
# no game calls (the ini editor, the value rules, declarations and the built-in entries, the
# queue, the file hash, the mod switches, the plugin list's names and order, settings pages and
# what Accept saves, the mod registry, and the files on disk behind them) and the helper
# header, so code that GCC reads differently from MSVC fails here before it reaches a mod.
# The compiler is found as tools/build-mingw.sh finds it, and the flags are the same, with
# -Wextra and -Werror on top: the code under test has nothing vendored, so it is held to
# no warnings at all, as /WX holds it in Visual Studio.
#
# What it needs: the i686 MinGW-w64 g++ that tools/build-mingw.sh names (CXX_MINGW names
# another). On Windows, WinLibs' i686 GCC on the PATH in Git Bash.
#
# Usage: tools/test-mingw.sh [--build-only] [--corpus <folder>] [Debug|Release]
#
# The output is Debug-mingw/SC4OptionsAPITests.exe (or Release-mingw/...), Debug by default
# as in run-tests.ps1. It runs on Windows (Git Bash, MSYS or Cygwin); elsewhere, or with
# --build-only, it is only built, since Linux cannot run it without Wine. --corpus passes a
# folder of .ini files on to the corpus tests. The exit code is the tests' own.

set -euo pipefail

# Read the arguments
configuration="Debug"
isBuildOnly=false
corpus=""
while [ "$#" -gt 0 ]; do
	case "$1" in
		--build-only)
			isBuildOnly=true
			;;
		--corpus)
			if [ "$#" -lt 2 ]; then
				echo "test-mingw: --corpus needs a folder." >&2
				exit 2
			fi
			corpus="$2"
			shift
			;;
		Debug|Release)
			configuration="$1"
			;;
		*)
			echo "Usage: tools/test-mingw.sh [--build-only] [--corpus <folder>] [Debug|Release]" >&2
			exit 2
			;;
	esac
	shift
done

repository="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
objects="$repository/obj/mingw-tests/$configuration"
output="$repository/$configuration-mingw"

# The POSIX threads flavour where the system has both, as tools/build-mingw.sh picks it
compiler="${CXX_MINGW:-}"
if [ -z "$compiler" ]; then
	compiler="i686-w64-mingw32-g++"
	command -v i686-w64-mingw32-g++-posix > /dev/null && compiler="i686-w64-mingw32-g++-posix"
fi
if ! command -v "$compiler" > /dev/null; then
	echo "test-mingw: $compiler not found; install the MinGW-w64 i686 cross compiler." >&2
	exit 1
fi

# The flags are arrays rather than strings, since the include paths hold the repository's
# path, which may have spaces in it ("SimCity 4"). A string expanded unquoted splits there.

# The definitions of tests/SC4OptionsAPITests.vcxproj: the plugin's, for a console program
defines=(-DWIN32 -D_CONSOLE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS)
if [ "$configuration" = "Debug" ]; then
	defines+=(-D_DEBUG)
	optimisation=(-O0 -g)
else
	defines+=(-DNDEBUG)
	optimisation=(-O2)
fi

# The plugin's search order, then tests/ for the harness
includes=("-I$repository/vendor/include" "-I$repository/include" "-I$repository/src" "-I$repository/tests")

# SSE2 for floats, as in tools/build-mingw.sh, so both builds round the same way
instructions=(-msse2 -mfpmath=sse)

# tools/build-mingw.sh's warnings, which it keeps quiet for the vendored GZCOM code, with
# -Wextra and -Werror added. GCC lets a -Wno- option win over -Wextra in any order.
warnings=(-Wall -Wextra -Werror -Wno-unknown-pragmas -Wno-unused-function -Wno-unused-variable -Wno-cast-function-type -Wno-attributes -Wno-ignored-qualifiers -Wno-missing-field-initializers -Wno-unused-parameter)

flags=("${optimisation[@]}" "${instructions[@]}" "${defines[@]}" "${includes[@]}" "${warnings[@]}")

# The plugin's sources under test, as listed in the test project
sources=(
	"$repository/src/BuiltInDeclarations.cpp"
	"$repository/src/Declarations.cpp"
	"$repository/src/FileHash.cpp"
	"$repository/src/IniDocument.cpp"
	"$repository/src/IniFiles.cpp"
	"$repository/src/Logger.cpp"
	"$repository/src/ModOptionsPage.cpp"
	"$repository/src/ModRegistry.cpp"
	"$repository/src/ModSwitches.cpp"
	"$repository/src/PendingWrites.cpp"
	"$repository/src/PluginNames.cpp"
	"$repository/src/QueueStore.cpp"
	"$repository/src/SettingValues.cpp"
	"$repository/src/SettingsPage.cpp"
	"$repository/src/SettingsSave.cpp"
	"$repository/src/WindowsText.cpp"
	"$repository/src/WriteJournal.cpp"
)

mkdir -p "$objects" "$output"

# Compile each source: the tests and the plugin's parts as C++20, the helper's compile check
# as C++17, the oldest standard the helper promises a mod
objectFiles=()
for source in "$repository"/tests/*.cpp "${sources[@]}"; do
	standard=-std=c++20
	[ "$(basename "$source")" = "HelperCompileCheck17.cpp" ] && standard=-std=c++17

	object="$objects/$(basename "${source%.cpp}").o"
	objectFiles+=("$object")
	"$compiler" "$standard" "${flags[@]}" -c "$source" -o "$object"
done

# Link statically, as the plugin is, so the program runs without MinGW's runtime DLLs on
# the PATH. bcrypt for FileHash.cpp's SHA-256.
program="$output/SC4OptionsAPITests.exe"
"$compiler" -o "$program" "${objectFiles[@]}" \
	-static -static-libgcc -static-libstdc++ \
	-lbcrypt

echo "test-mingw: $program"

# Run it where Windows programs run
case "$(uname -s)" in
	MINGW*|MSYS*|CYGWIN*)
		isWindows=true
		;;
	*)
		isWindows=false
		;;
esac

if [ "$isBuildOnly" = true ] || [ "$isWindows" = false ]; then
	exit 0
fi

arguments=()
if [ -n "$corpus" ]; then
	arguments+=(--corpus "$corpus")
fi

# Its exit code is the script's, so set -e must not end the script first
status=0
"$program" "${arguments[@]}" || status=$?
exit "$status"
