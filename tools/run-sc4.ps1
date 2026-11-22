# Deploys SC4OptionsAPI.dll, runs SimCity 4 until the plugin has written its report or a
# time limit passes, stops the game, and collects the log.
#
#   pwsh tools/run-sc4.ps1
#   pwsh tools/run-sc4.ps1 -Configuration Debug -Seconds 300 -Label city -NoStopAtReport
#
# The game has to be started through steam://run. Launching the executable directly does
# not work: it is wrapped in Steam's DRM, so it hands off to Steam and exits within a few
# seconds without loading a single plugin. Going through Steam costs one confirmation
# click per run.
#
# The DLL goes into the Plugins folder of the game's own install, whose plugins load before
# those in the user dir, and the game is started with a separate user dir, as scvk's runs
# are. Both default to this machine's layout.

param(
	# The most the game runs once it has started
	[int]$Seconds = 120,

	[ValidateSet("Debug", "Release")]
	[string]$Configuration = "Release",

	# Appended to the captured log's filename, so runs can be told apart
	[string]$Label = "",

	# Keep the game running for the full time instead of stopping once the report is written
	[switch]$NoStopAtReport,

	# Seconds to wait for the game to appear after Steam is asked to launch it. Generous,
	# because confirming the Steam prompt is a manual step.
	[int]$LaunchTimeout = 120,

	[int]$AppId = 24780,

	# Where the DLL is copied, and so where its log and settings live
	[string]$PluginsDir = "S:\SteamLibrary\steamapps\common\SimCity 4 Deluxe\Plugins",

	# The game's user dir, which holds its saves, regions and a Plugins folder of its own
	[string]$UserDir = "S:\SimCity4Data\_ModdingData",

	# The LogLevel the plugin runs with. Debug by default, for the full property list; the
	# live setting is put back after the run.
	[ValidateSet("debug", "info", "warn", "error", "off")]
	[string]$LogLevel = "debug",

	# More of the game's own launch options, such as -w or -r1920x1080x32
	[string[]]$GameArguments = @()
)

$ErrorActionPreference = "Stop"

#// Constants

$repositoryRoot = Split-Path $PSScriptRoot -Parent

$userDirectory = $UserDir.TrimEnd("\")
$builtDll = Join-Path $repositoryRoot "$Configuration\SC4OptionsAPI.dll"
$liveDll = Join-Path $PluginsDir "SC4OptionsAPI.dll"
$liveLog = Join-Path $PluginsDir "SC4OptionsAPI.log"
$liveSettings = Join-Path $PluginsDir "SC4OptionsAPI.ini"
$sampleSettings = Join-Path $repositoryRoot "SC4OptionsAPI.ini"
$logDirectory = Join-Path $repositoryRoot "logs"
$gameImageName = "SimCity 4.exe"

# The line the plugin writes last at startup, once the graphics report is done
$reportDoneText = "Render properties:"

# The game's own arguments. The trailing separator on UserDir matters to the game's parser.
$gameArguments = @(
	"-UserDir:$userDirectory\"
) + $GameArguments

#// Private Functions

# Every running process whose image is SimCity 4 itself
function Get-SimCity {
	return Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.EndsWith($gameImageName) }
}

# Asks the game to close, then insists
function Stop-SimCity {
	param([System.Diagnostics.Process]$Process)

	if ($null -eq $Process -or $Process.HasExited) { return }

	# The polite close opens the game's quit confirmation rather than quitting, so it
	# rarely works, but it costs only a few seconds to try.
	Write-Host "  asking pid $($Process.Id) to close"
	try { $Process.CloseMainWindow() | Out-Null } catch { }

	if ($Process.WaitForExit(5000)) {
		Write-Host "  closed cleanly"
		return
	}

	Write-Host "  did not close, stopping it"
	try { $Process.Kill() } catch { }
	try { $Process.WaitForExit(10000) | Out-Null } catch { }
}

# Settings text with LogLevel set, keeping its other lines and its line endings
function Set-LogLevelSetting {
	param([string]$Settings, [string]$Level)

	$newline = if ($Settings -match "`r`n") { "`r`n" } else { "`n" }

	if ($Settings -match "(?m)^LogLevel=") {
		return $Settings -replace "(?m)^LogLevel=[^\r\n]*", "LogLevel=$Level"
	}

	if ($Settings -match "(?m)^\[Logging\]") {
		return $Settings -replace "(?m)^\[Logging\][^\r\n]*", "[Logging]${newline}LogLevel=$Level"
	}

	return $Settings.TrimEnd() + "${newline}${newline}[Logging]${newline}LogLevel=$Level$newline"
}

# Whether the live log holds the line the plugin writes once its report is done
function Test-ReportDone {
	if (-not (Test-Path $liveLog)) { return $false }

	# Read it shared, since the game holds it open for writing
	try {
		$stream = [System.IO.File]::Open($liveLog, "Open", "Read", "ReadWrite")
		$reader = New-Object System.IO.StreamReader($stream)
		$text = $reader.ReadToEnd()
		$reader.Close()
		return $text.Contains($reportDoneText)
	} catch {
		return $false
	}
}

#// Entry Point

if (-not (Test-Path $PluginsDir)) { throw "Not found: $PluginsDir" }
if (-not (Test-Path $userDirectory)) { throw "Not found: $userDirectory" }
if (-not (Test-Path $builtDll)) { throw "No $Configuration build at $builtDll" }

# Refuse to run over a game that is already open
#
# It may be someone playing, or another project's test run, so it is not this script's to
# stop. The deploy would fail anyway while the game holds the DLL.
$runningGame = Get-SimCity
if ($runningGame) { throw "SimCity 4 is already running (pid $($runningGame.Id -join ", ")). Close it first." }

# Deploy the build and clear the old log
Copy-Item $builtDll $liveDll -Force
Write-Host "deployed $Configuration SC4OptionsAPI.dll ($((Get-Item $liveDll).Length) bytes)"

if (Test-Path $liveLog) { [System.IO.File]::Delete($liveLog) }

# Set the log level for the run
#
# The plugin reads it from the live ini and nowhere else. The original text goes back once
# the game has stopped, so a run leaves the settings the game is played with alone. With no
# live ini yet, the run starts from the sample one and leaves it in place afterwards.
$hadSettings = Test-Path $liveSettings
$originalSettings = if ($hadSettings) { [System.IO.File]::ReadAllText($liveSettings) } else { [System.IO.File]::ReadAllText($sampleSettings) }
[System.IO.File]::WriteAllText($liveSettings, (Set-LogLevelSetting -Settings $originalSettings -Level $LogLevel))
Write-Host "log level $LogLevel for this run"

try {
	# Launch the game through Steam
	$steamUrl = "steam://run/$AppId//" + ($gameArguments -join " ") + "/"

	Write-Host "launching through Steam"
	Write-Host "  >>> confirm the launch in Steam if it asks <<<"
	Start-Process $steamUrl | Out-Null

	# Wait for it to appear
	#
	# Steam takes a while, and the confirmation is a human in the loop, so the timer only
	# starts once the process actually exists.
	$game = $null
	$launchDeadline = (Get-Date).AddSeconds($LaunchTimeout)

	while ((Get-Date) -lt $launchDeadline) {
		$game = Get-SimCity | Select-Object -First 1
		if ($game) { break }
		Start-Sleep -Milliseconds 500
	}

	if (-not $game) {
		throw "SimCity 4 did not start within $LaunchTimeout seconds. Was the Steam prompt confirmed?"
	}

	Write-Host "  started, pid $($game.Id); running for up to $Seconds seconds"

	# Let it run until the report is written or the time is up
	$deadline = (Get-Date).AddSeconds($Seconds)
	$hasExitedEarly = $false

	while ((Get-Date) -lt $deadline) {
		if ($game.HasExited) { $hasExitedEarly = $true; break }

		if (-not $NoStopAtReport -and (Test-ReportDone)) {
			Write-Host "  report written after $([int]((Get-Date) - $game.StartTime).TotalSeconds)s"
			Start-Sleep -Seconds 2
			break
		}

		Start-Sleep -Milliseconds 500
	}

	if ($hasExitedEarly) {
		Write-Host "  the game exited on its own (code $($game.ExitCode))"
	} else {
		Stop-SimCity -Process $game
	}
} finally {
	# Put the settings back as they were before the run, or as the sample has them
	[System.IO.File]::WriteAllText($liveSettings, $originalSettings)

	if (-not $hadSettings) {
		Write-Host "left the sample SC4OptionsAPI.ini beside the DLL"
	}
}

# Collect the log
#
# It is flushed line by line, so it is complete the moment the process stops. The copy is
# retried for a few seconds, since the file can still be held for a moment after the exit.
if (-not (Test-Path $liveLog)) {
	Write-Warning "No log was produced at $liveLog. The DLL may not have been loaded at all."
	exit 1
}

if (-not (Test-Path $logDirectory)) { New-Item -ItemType Directory -Path $logDirectory | Out-Null }

$timestamp = Get-Date -Format "yyyyMMdd-HHmmss"
$suffix = if ($Label) { "-$Label" } else { "" }
$capturedLog = Join-Path $logDirectory "SC4OptionsAPI-$timestamp$suffix.log"
$copyDeadline = (Get-Date).AddSeconds(15)

while ($true) {
	try {
		Copy-Item $liveLog $capturedLog -ErrorAction Stop
		break
	} catch {
		if ((Get-Date) -ge $copyDeadline) { throw }
		Start-Sleep -Milliseconds 500
	}
}

Write-Host "log saved to $capturedLog"
