#!/usr/bin/env bash
#
# Builds SC4OptionsAPI.dll on Linux with the MinGW-w64 cross compiler.
#
# The DLL is the same 32-bit Windows library Visual Studio builds, the one SimCity 4
# loads on Windows and under Wine or Proton on Linux. The release is built with
# Visual Studio; this is for building and checking it from Linux.
#
# What it needs:
#   - i686-w64-mingw32-g++, the POSIX threads flavour (Debian and Ubuntu: g++-mingw-w64-i686),
#     and the i686-w64-mingw32-windres that package brings along (WINDRES_MINGW names another)
#   - nothing else: the GZCOM headers are in vendor/include
#
# It also runs on Windows from Git Bash, with WinLibs' i686 GCC on the PATH and
# WINDRES_MINGW=windres, since that toolchain's windres has no prefix.
#
# Usage: tools/build-mingw.sh [Release|Debug]
#
# The output is Release-mingw/SC4OptionsAPI.dll (or Debug-mingw/SC4OptionsAPI.dll).
#
# This DLL is for checking the build, not for playing. Every patch first reads the game's
# code to check it is the version expected, and that read is guarded with MSVC's
# structured exception handling, which MinGW does not have. Without it the read reports
# failure, so each patch logs a warning and stays off, and most of the plugin with them.

set -euo pipefail

configuration="${1:-Release}"
repository="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
objects="$repository/obj/mingw/$configuration"
output="$repository/$configuration-mingw"

# The POSIX threads flavour where the system has both, for the standard library's threads
compiler="${CXX_MINGW:-}"
if [ -z "$compiler" ]; then
	compiler="i686-w64-mingw32-g++"
	command -v i686-w64-mingw32-g++-posix > /dev/null && compiler="i686-w64-mingw32-g++-posix"
fi
if ! command -v "$compiler" > /dev/null; then
	echo "build-mingw: $compiler not found; install the MinGW-w64 i686 cross compiler." >&2
	exit 1
fi

# The flags are arrays rather than strings, since the include paths hold the repository's
# path, which may have spaces in it ("SimCity 4"). A string expanded unquoted splits there.

# The same definitions and language as the Visual Studio project
defines=(-DWIN32 -D_WINDOWS -D_USRDLL -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS)
if [ "$configuration" = "Debug" ]; then
	defines+=(-D_DEBUG)
	optimisation=(-O0 -g)
else
	defines+=(-DNDEBUG)
	optimisation=(-O2)
fi

# The same search order as the Visual Studio project: the GZCOM headers, the public
# headers other plugins include, then the plugin's own
includes=("-I$repository/vendor/include" "-I$repository/include" "-I$repository/src")

# SSE2 for floats, which Visual Studio's 32-bit compiler uses unless told otherwise, so
# both builds round the same way. MinGW's GCC realigns the stack wherever SSE needs it,
# since 32-bit Windows only keeps it 4-byte aligned.
instructions=(-msse2 -mfpmath=sse)

warnings=(-Wall -Wno-unknown-pragmas -Wno-unused-function -Wno-unused-variable -Wno-cast-function-type -Wno-attributes -Wno-ignored-qualifiers -Wno-missing-field-initializers -Wno-unused-parameter)

flags=(-std=c++20 "${optimisation[@]}" "${instructions[@]}" "${defines[@]}" "${includes[@]}" "${warnings[@]}")

mkdir -p "$objects" "$output"

# Compile each source
objectFiles=()
for source in "$repository"/src/*.cpp "$repository"/vendor/src/*.cpp; do
	object="$objects/$(basename "${source%.cpp}").o"
	objectFiles+=("$object")
	"$compiler" "${flags[@]}" -c "$source" -o "$object"
done

# Compile the version resource with the windres beside the compiler
#
# The same prefix names both, and MinGW-w64's binutils, which the compiler package
# depends on, holds it.
#
# windres hands the input file and its include paths to the preprocessor as one command
# line without quoting them, so a space in the repository's path breaks it. It runs from
# inside src/ with a relative name instead, where version.h is found beside the script.
windres="${WINDRES_MINGW:-${compiler%g++*}windres}"
resource="$objects/SC4OptionsAPI.res.o"
(cd "$repository/src" && "$windres" -O coff SC4OptionsAPI.rc -o "$resource")
objectFiles+=("$resource")

# Link
#
# The one export the game looks up, GZDllGetGZCOMDirector, is marked in the vendored
# director, and MinGW exports a plain C function under its own name, as Visual Studio
# does, so no .def file is needed. Statically, so the DLL needs no MinGW runtime DLLs
# beside it, which neither Windows nor Wine has. bcrypt for FileHash.cpp's SHA-256.
"$compiler" -shared -o "$output/SC4OptionsAPI.dll" "${objectFiles[@]}" \
	-static -static-libgcc -static-libstdc++ \
	-luser32 -lversion -lbcrypt

echo "build-mingw: $output/SC4OptionsAPI.dll"
