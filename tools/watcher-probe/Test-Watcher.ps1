# Tests the game's Plugins folder watcher with the probes from build.sh
# (docs/mod-options.md 9, step 3). Run in three phases:
#
#   pwsh tools/watcher-probe/Test-Watcher.ps1 -Phase Setup     before starting the game
#   pwsh tools/watcher-probe/Test-Watcher.ps1 -Phase Drive     while it starts; then quit it
#   pwsh tools/watcher-probe/Test-Watcher.ps1 -Phase Cleanup   after it has closed
#
# Setup puts the probes in the test user folder's Plugins, B and C switched off in their
# inis. Drive waits for the region view, then changes files there the way SC4 Options API
# would, in place and by creating one, a few seconds apart, and finally switches C on in
# place. Every step is logged to WatcherProbe.log beside the Plugins folder, next to the
# probes' own lines, so the log reads as one timeline. Cleanup removes everything the test
# added and prints the log.

param(
	[Parameter(Mandatory = $true)]
	[ValidateSet("Setup", "Drive", "Cleanup")]
	[string]$Phase,

	[string]$UserDir = "S:\SimCity4Data\_ModdingData",

	# SC4 Options API's log, which says when the region view is up
	[string]$OptionsApiLog = "S:\SteamLibrary\steamapps\common\SimCity 4 Deluxe\Plugins\SC4OptionsAPI.log",

	# How long to wait for the region view before giving up
	[int]$RegionTimeoutSeconds = 600,

	# The pause after each step, for any loader rerun to show in the log
	[int]$StepSeconds = 6
)

$ErrorActionPreference = "Stop"

$pluginsFolder = Join-Path $UserDir "Plugins"
$timelinePath = Join-Path $UserDir "WatcherProbe.log"
$buildFolder = Join-Path $PSScriptRoot "build"
$probeNames = @("SC4WatcherProbeA", "SC4WatcherProbeB", "SC4WatcherProbeC")
$switchedOffProbes = @("SC4WatcherProbeB", "SC4WatcherProbeC")
$dummyPath = Join-Path $pluginsFolder "WatcherProbe-dummy.txt"
$createdPath = Join-Path $pluginsFolder "WatcherProbe-created.txt"
$shutdownPath = Join-Path $pluginsFolder "WatcherProbe-created-at-shutdown.txt"
$regionLine = "Added the Mod Options button to the region view's toolbar"

# Appends a line to the shared timeline, in the probes' format
function Write-Timeline([string]$message) {
	$line = "{0} test script: {1}`r`n" -f (Get-Date -Format "HH:mm:ss.fff"), $message
	[System.IO.File]::AppendAllText($timelinePath, $line)
	Write-Host $message
}

# Rewrites a file's whole contents through one handle opened on the existing file, as SC4
# Options API's ini writer does: no file is created, renamed or deleted, and the length is
# set to the new contents, which shrinks or grows the file in place
function Set-ContentInPlace([string]$path, [string]$text) {
	$bytes = [System.Text.Encoding]::ASCII.GetBytes($text)
	$stream = [System.IO.FileStream]::new($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
	try {
		$stream.Write($bytes, 0, $bytes.Length)
		$stream.SetLength($bytes.Length)
		$stream.Flush($true)
	}
	finally {
		$stream.Dispose()
	}
}

# The ini that switches a probe on or off at the next load
function Get-SwitchText([bool]$isOn) {
	$word = if ($isOn) { "true" } else { "false" }
	return "[Admin]`r`nEnabled=$word`r`n"
}

switch ($Phase) {
	"Setup" {
		foreach ($name in $probeNames) {
			Copy-Item -LiteralPath (Join-Path $buildFolder "$name.dll") -Destination $pluginsFolder -Force
		}

		foreach ($name in $switchedOffProbes) {
			[System.IO.File]::WriteAllText((Join-Path $pluginsFolder "$name.ini"), (Get-SwitchText $false))
		}

		[System.IO.File]::WriteAllText($dummyPath, "A file the test grows and shrinks in place.`r`n")
		foreach ($path in @($createdPath, $shutdownPath, $timelinePath)) {
			if (Test-Path -LiteralPath $path) {
				Remove-Item -LiteralPath $path
			}
		}

		Write-Timeline "set up: probe A on, B and C off, in $pluginsFolder"
	}

	"Drive" {
		# Wait for the region view, after which the game's watchers run. The log of an earlier
		# run holds the same line until the game empties it at start, so only a log written
		# since this phase began counts.
		$startTime = Get-Date
		$deadline = $startTime.AddSeconds($RegionTimeoutSeconds)
		Write-Timeline "waiting for the region view"
		while ($true) {
			if ((Get-Date) -gt $deadline) {
				Write-Timeline "gave up waiting for the region view"
				exit 1
			}

			if ((Test-Path -LiteralPath $OptionsApiLog) -and (Get-Item -LiteralPath $OptionsApiLog).LastWriteTime -gt $startTime) {
				$text = Get-Content -LiteralPath $OptionsApiLog -Raw
				if ($null -ne $text -and $text.Contains($regionLine)) {
					break
				}
			}

			Start-Sleep -Seconds 1
		}

		Start-Sleep -Seconds $StepSeconds

		Write-Timeline "step 1: B's ini says Enabled=true, written in place (shorter)"
		Set-ContentInPlace (Join-Path $pluginsFolder "SC4WatcherProbeB.ini") (Get-SwitchText $true)
		Start-Sleep -Seconds $StepSeconds

		Write-Timeline "step 2: the dummy file grown in place"
		Set-ContentInPlace $dummyPath ("A file the test grows and shrinks in place.`r`n" + ("x" * 1000) + "`r`n")
		Start-Sleep -Seconds $StepSeconds

		Write-Timeline "step 3: the dummy file shrunk in place"
		Set-ContentInPlace $dummyPath "short`r`n"
		Start-Sleep -Seconds $StepSeconds

		Write-Timeline "step 4: a new file created in the Plugins folder (B should load now)"
		[System.IO.File]::WriteAllText($createdPath, "Created while the game runs.`r`n")
		Start-Sleep -Seconds $StepSeconds

		Write-Timeline "step 5: C's ini says Enabled=true, written in place; quit the game normally now"
		Set-ContentInPlace (Join-Path $pluginsFolder "SC4WatcherProbeC.ini") (Get-SwitchText $true)
		Write-Timeline "done driving; probe A creates a file after the game stops watching, which must not load C"
	}

	"Cleanup" {
		foreach ($name in $probeNames) {
			foreach ($extension in @("dll", "ini")) {
				$path = Join-Path $pluginsFolder "$name.$extension"
				if (Test-Path -LiteralPath $path) {
					Remove-Item -LiteralPath $path
				}
			}
		}

		foreach ($path in @($dummyPath, $createdPath, $shutdownPath)) {
			if (Test-Path -LiteralPath $path) {
				Remove-Item -LiteralPath $path
			}
		}

		Write-Host "Removed the probes and their files from $pluginsFolder. The timeline:"
		if (Test-Path -LiteralPath $timelinePath) {
			Get-Content -LiteralPath $timelinePath
		}
	}
}
