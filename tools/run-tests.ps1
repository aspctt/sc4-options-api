# Builds the unit tests in tests\ with Visual Studio and runs them.
#
#   pwsh tools/run-tests.ps1
#   pwsh tools/run-tests.ps1 -Configuration Release
#   pwsh tools/run-tests.ps1 -Corpus external-files\phase3-research\work\ini-real
#
# The tests are a console program, tests\SC4OptionsAPITests.vcxproj, built with the plugin's
# own warnings and settings into Debug\ or Release\ beside the DLL. It is not part of
# SC4OptionsAPI.sln, so the release build never builds it. The script exits with the
# program's exit code: 0 when every check passed, 1 when one failed or the program stopped
# part way, 2 for bad arguments. The script gives 2 itself, before building, for an unknown
# configuration, a missing corpus folder or an argument it does not take. A parameter named
# with no value after it is the one exception: PowerShell refuses that before the script
# starts, with 1.
#
# -Corpus runs the corpus tests as well, over every *.ini in the folder given: real mods'
# inis, copied there by hand, read by the plugin's editor and the helper header alike.
#
# tools/test-mingw.sh builds and runs the same tests with MinGW, and .github/workflows/tests.yml
# runs this script for both configurations on every push.

# No validation attributes on the parameters: PowerShell refuses a value they reject with
# exit code 1, the code of a failed check, so the values are checked below instead. An
# argument the block does not take lands in $args, also checked below, where it would
# otherwise be dropped without a word.
param(
	# The configuration to build and run: Debug or Release. Debug checks more at run time,
	# such as indexes into the standard containers; Release is the code the plugin ships with.
	[string]$Configuration = "Debug",

	# A folder of .ini files for the corpus tests
	[string]$Corpus
)

$ErrorActionPreference = "Stop"

#// Constants

$repositoryRoot = Split-Path $PSScriptRoot -Parent
$testProject    = Join-Path $repositoryRoot "tests\SC4OptionsAPITests.vcxproj"
$testProgram    = Join-Path $repositoryRoot "$Configuration\SC4OptionsAPITests.exe"

# vswhere ships with every Visual Studio installer and finds its tools wherever the edition
# put them.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"

#// Private Functions

# Names what is wrong with the arguments and ends the script with exit code 2, as the test
# program does for its own, so a caller can tell a usage error from a failed check. Written
# to stderr directly, since Write-Error under "Stop" would throw and end the script with 1.
function Stop-WithUsage([string]$Problem) {
	[Console]::Error.WriteLine("run-tests: $Problem")
	[Console]::Error.WriteLine("Usage: pwsh tools/run-tests.ps1 [-Configuration Debug|Release] [-Corpus <folder>]")
	exit 2
}

#// Entry Point

# Check the arguments first, so a mistyped one is named before the build runs
if ($args.Count -gt 0) { Stop-WithUsage "Unknown arguments: $($args -join ' ')" }
if ($Configuration -notin "Debug", "Release") { Stop-WithUsage "The configuration must be Debug or Release, not $Configuration" }

$arguments = @()
if ($Corpus) {
	# A folder in particular, as the program refuses a file given as its corpus
	if (-not (Test-Path -LiteralPath $Corpus -PathType Container)) { Stop-WithUsage "Corpus folder not found: $Corpus" }

	$arguments += "--corpus", (Resolve-Path -LiteralPath $Corpus).ProviderPath
}

# Build
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
if (-not $msbuild) { throw "MSBuild not found" }

& $msbuild $testProject -p:Configuration=$Configuration -p:Platform=Win32 -v:minimal -nologo
if ($LASTEXITCODE -ne 0) { throw "The $Configuration build of the tests failed" }

# Run
& $testProgram @arguments
exit $LASTEXITCODE
