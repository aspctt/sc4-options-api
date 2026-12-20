# Puts the step 5 probes from build.sh into the test user folder's Plugins for the in-game
# checks of docs/mod-options.md 9, step 5, shows what the game and SC4 Options API made of
# them, and puts everything back after:
#
#   pwsh -NoProfile -File tools/watcher-probe/Step5-Plugins.ps1 -Stage     before the first run
#   pwsh -NoProfile -File tools/watcher-probe/Step5-Plugins.ps1 -Show      after each run
#   pwsh -NoProfile -File tools/watcher-probe/Step5-Plugins.ps1 -Restore   after the last run
#
# Stage -WithDeclarations also copies the step 6 test files from tools/watcher-probe/step6/:
# declarations for three of the probes (one with a row of each kind, one for the probe that
# does not run, one that is not usable) and SC4Step6Kinds.ini, the kinds probe's values.
#
# Stage first copies what the test may add or change to logs/step5/<timestamp>/, with a
# manifest: any file in Plugins with a probe's name (normally none), the user folder's
# SC4OptionsAPI folder whole and WatcherProbe.log. Then it copies the four probes and
# SC4Step5ProbeOff.ini into Plugins and starts a fresh WatcherProbe.log beside that folder.
#
# Restore keeps what the test left in <backup>\after\ for the record, then puts back what the
# manifest saw: every file with a probe's name in Plugins removed or copied back (the inis SC4
# Options API created for switched-off probes included), the SC4OptionsAPI folder as it was
# (Pending.ini, Writing.ini, LastClose.ini and the backups the test made gone) and
# WatcherProbe.log as it was. It checks the whole manifest before it changes anything, as the
# manifest is a file anyone can edit: the paths it acts on are rebuilt from the manifest's
# user folder, and a manifest whose own paths differ from those, or that names any file but
# the probes' or a path outside SC4OptionsAPI, is refused.
#
# Show prints the probes' files, their inis, Pending.ini, Writing.ini, LastClose.ini when there
# is one, the backups SC4 Options API keeps and the end of WatcherProbe.log.
#
# All three refuse to run while SimCity 4 is running, and none touches the game's own Plugins
# folder: a user folder whose Plugins folder is that one is refused. -WhatIf shows what Stage
# or Restore would do without doing it.

[CmdletBinding(SupportsShouldProcess = $true)]
param(
	# What to do; exactly one of the three
	[switch]$Stage,
	[switch]$Restore,
	[switch]$Show,

	# Stage only: also copy the step 6 declarations and SC4Step6Kinds.ini into Plugins
	[switch]$WithDeclarations,

	# Where the step 6 test files are
	[string]$DeclarationFolder = (Join-Path $PSScriptRoot "step6"),

	# The game's user folder, as tools/run-sc4.ps1 starts the game with -UserDir. Its Plugins
	# folder gets the probes; its SC4OptionsAPI folder is SC4 Options API's own.
	[string]$UserDir = "S:\SimCity4Data\_ModdingData",

	# The game's own Plugins folder, never used: only compared with the user folder's
	[string]$GamePluginsDir = "S:\SteamLibrary\steamapps\common\SimCity 4 Deluxe\Plugins",

	# Where build.sh put the probes
	[string]$BuildFolder = (Join-Path $PSScriptRoot "build"),

	# Where Stage keeps its backups and manifest, one folder per stage
	[string]$BackupRoot = (Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) "logs\step5"),

	# The manifest Restore works from; by default the newest one not restored yet
	[string]$Manifest = "",

	# How many lines of WatcherProbe.log Show prints
	[int]$TailLines = 30,

	# The process all three refuse to run beside
	[string]$GameProcessName = "SimCity 4"
)

$ErrorActionPreference = "Stop"

#// Constants

# The names of what the test works with inside a user folder. Stage and Restore both build
# the paths from these, so Restore acts only where Stage could have put something.
$pluginsFolderName = "Plugins"
$stateFolderName = "SC4OptionsAPI"

# The probes log one folder above their own, so beside the user folder's Plugins
$watcherLogName = "WatcherProbe.log"

$userDirectory = $UserDir.TrimEnd("\", "/")
$pluginsFolder = Join-Path $userDirectory $pluginsFolderName
$stateFolder = Join-Path $userDirectory $stateFolderName
$watcherLogPath = Join-Path $userDirectory $watcherLogName

$probeNames = @("SC4Step5ProbeOn", "SC4Step5ProbeOff", "SC4Step5Plain", "SC4Step5Failing")

# The probes' files Stage copies in: the four DLLs and the ini the switched-off one ships with
$shippedFiles = @("SC4Step5ProbeOn.dll", "SC4Step5ProbeOff.dll", "SC4Step5Plain.dll", "SC4Step5Failing.dll", "SC4Step5ProbeOff.ini")

# Every file with a probe's name the test may add or change in Plugins: the DLL, its loader
# ini (shipped, or created by SC4 Options API when a probe without one is switched off) and
# sc4pac's copy of that ini, which the test never makes but someone may add for an extra case
$trackedSuffixes = @(".dll", ".ini", "_sc4pacnew.ini")
$trackedFileNames = @(foreach ($name in $probeNames) { foreach ($suffix in $trackedSuffixes) { "$name$suffix" } })

# The step 6 test files -WithDeclarations copies in, and the files SC4 Options API may make
# from them: tracked always, so a stage with them and a stage without both restore whole
$declarationFiles = @("SC4Step5ProbeOn.OptionsAPI.ini", "SC4Step5ProbeOff.OptionsAPI.ini", "SC4Step5Plain.OptionsAPI.ini", "SC4Step6Kinds.ini")
$trackedFileNames += $declarationFiles
$trackedFileNames += "SC4Step6Kinds_sc4pacnew.ini"

# SC4 Options API's files that a test must not start with: the queue and the write record are
# applied at the first start, and what the last close found is shown on its page, so each
# would mix with what the checks expect
$sessionFileNames = @("Pending.ini", "Writing.ini", "LastClose.ini")

#// Private Functions

# A full path without a trailing separator, for comparing folders as text
function Get-FullPath([string]$path) {
	return [System.IO.Path]::GetFullPath($path).TrimEnd("\", "/")
}

# The folder a path names once a link at its end is followed, as a full path
function Get-RealFolder([string]$path) {
	$fullPath = Get-FullPath $path
	if (-not (Test-Path -LiteralPath $fullPath -PathType Container)) {
		return $fullPath
	}

	# Null for a plain folder; for a link or junction, its final target
	$target = [System.IO.Directory]::ResolveLinkTarget($fullPath, $true)
	if ($null -eq $target) {
		return $fullPath
	}

	return Get-FullPath $target.FullName
}

# Why the test must not use a user folder, or an empty text when it may: its Plugins folder,
# links followed, must not be the game's own, nor may the folder be a game install itself
function Get-UserFolderProblem([string]$userFolder) {
	$plugins = Join-Path $userFolder $pluginsFolderName
	if ([string]::Equals((Get-RealFolder $plugins), (Get-FullPath $GamePluginsDir), [System.StringComparison]::OrdinalIgnoreCase)) {
		return "$plugins is the game's own Plugins folder, which this script never touches."
	}

	if (Test-Path -LiteralPath (Join-Path $userFolder "Apps\SimCity 4.exe") -PathType Leaf) {
		return "$userFolder holds the game itself, so its Plugins folder is the game's own, which this script never touches."
	}

	return ""
}

# Whether the game is running, which would hold the probes and write the files any moment
function Test-GameRunning {
	return $null -ne (Get-Process -Name $GameProcessName -ErrorAction SilentlyContinue)
}

# Appends a line to WatcherProbe.log in the probes' own format, so the log reads as one timeline
function Write-Timeline([string]$message) {
	if (-not $PSCmdlet.ShouldProcess($watcherLogPath, "Append `"$message`"")) {
		return
	}

	$line = "{0} test script: {1}`r`n" -f (Get-Date -Format "HH:mm:ss.fff"), $message
	[System.IO.File]::AppendAllText($watcherLogPath, $line)
}

# Copies a file, making the folders above its new place first
function Copy-TestFile([string]$source, [string]$destination) {
	if (-not $PSCmdlet.ShouldProcess($destination, "Copy $source")) {
		return
	}

	$folder = Split-Path $destination -Parent
	if (-not (Test-Path -LiteralPath $folder -PathType Container)) {
		New-Item -ItemType Directory -Path $folder | Out-Null
	}

	Copy-Item -LiteralPath $source -Destination $destination -Force
}

# Copies a whole folder to a new place, which must not exist yet
function Copy-TestFolder([string]$source, [string]$destination) {
	if (-not $PSCmdlet.ShouldProcess($destination, "Copy the folder $source")) {
		return
	}

	$parent = Split-Path $destination -Parent
	if (-not (Test-Path -LiteralPath $parent -PathType Container)) {
		New-Item -ItemType Directory -Path $parent | Out-Null
	}

	Copy-Item -LiteralPath $source -Destination $destination -Recurse -Force
}

# Deletes a file or a whole folder the test made, when it is there
function Remove-TestItem([string]$path) {
	if (-not (Test-Path -LiteralPath $path)) {
		return
	}

	if (-not $PSCmdlet.ShouldProcess($path, "Remove")) {
		return
	}

	Remove-Item -LiteralPath $path -Recurse -Force
}

# Whether two files hold the same bytes; a missing one never matches
function Test-SameFile([string]$first, [string]$second) {
	if (-not (Test-Path -LiteralPath $first -PathType Leaf) -or -not (Test-Path -LiteralPath $second -PathType Leaf)) {
		return $false
	}

	return (Get-FileHash -LiteralPath $first).Hash -eq (Get-FileHash -LiteralPath $second).Hash
}

# Paths of every file under a folder, relative to it. Callers wrap the call in @(), as
# PowerShell hands back nothing for an empty list and a bare text for a list of one.
function Get-RelativeFilePaths([string]$folder) {
	if (-not (Test-Path -LiteralPath $folder -PathType Container)) {
		return @()
	}

	return @(Get-ChildItem -LiteralPath $folder -File -Recurse -Force | ForEach-Object { [System.IO.Path]::GetRelativePath($folder, $_.FullName) })
}

# Paths of every folder under a folder, relative to it, wrapped in @() by callers as above
function Get-RelativeFolderPaths([string]$folder) {
	if (-not (Test-Path -LiteralPath $folder -PathType Container)) {
		return @()
	}

	return @(Get-ChildItem -LiteralPath $folder -Directory -Recurse -Force | ForEach-Object { [System.IO.Path]::GetRelativePath($folder, $_.FullName) })
}

# The newest manifest under BackupRoot not restored yet, or null
function Find-OpenManifest {
	if (-not (Test-Path -LiteralPath $BackupRoot -PathType Container)) {
		return $null
	}

	# Stage folders are named by their time, so the newest sorts last
	$manifests = Get-ChildItem -LiteralPath $BackupRoot -Filter "manifest.json" -File -Recurse -Depth 1 | Sort-Object FullName -Descending
	foreach ($file in $manifests) {
		$data = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
		if ($null -eq $data.restoredAt) {
			return $file.FullName
		}
	}

	return $null
}

# Whether two paths name the same place as text, ignoring case as Windows does
function Test-SamePath([string]$first, [string]$second) {
	return [string]::Equals((Get-FullPath $first), (Get-FullPath $second), [System.StringComparison]::OrdinalIgnoreCase)
}

# Whether a manifest's entry is a path relative to a folder that stays inside it, as
# GetRelativePath gives them to Stage: not empty, not rooted (a drive or a leading
# separator), no ':' (a drive or a stream) and no '..' step out of the folder
function Test-InsidePath($relativePath) {
	if (-not ($relativePath -is [string]) -or $relativePath -eq "" -or $relativePath.Contains(":") -or [System.IO.Path]::IsPathRooted($relativePath)) {
		return $false
	}

	return @($relativePath -split "[\\/]") -notcontains ".."
}

# Why Restore must not act on a manifest, or an empty text when it may. Stage writes every
# path in it from the user folder and lists only the probes' file names, so anything else was
# edited or damaged since. Acting on it anyway could delete or overwrite files far from the
# test's, such as the game's own Plugins folder, so it is checked whole before anything
# changes, the backups Restore copies back included.
function Get-ManifestProblem($data, [string]$backupFolder) {
	# Integers come back from ConvertFrom-Json as Int64
	if (-not ($data.format -is [long] -and $data.format -eq 1)) {
		return "its format is not 1."
	}

	$userFolder = $data.userDir
	if (-not ($userFolder -is [string]) -or -not [System.IO.Path]::IsPathFullyQualified($userFolder)) {
		return "its userDir is not a full path."
	}

	# The user folder as Stage checked it, then every other path as Stage built it from there
	$problem = Get-UserFolderProblem $userFolder
	if ($problem) {
		return $problem
	}

	$expectedPaths = [ordered]@{
		pluginsFolder = Join-Path $userFolder $pluginsFolderName
		stateFolder = Join-Path $userFolder $stateFolderName
		watcherLog = Join-Path $userFolder $watcherLogName
	}

	foreach ($key in $expectedPaths.Keys) {
		$value = $data.$key
		if (-not ($value -is [string]) -or -not (Test-SamePath $value $expectedPaths[$key])) {
			return "its $key is not $($expectedPaths[$key]), the one Stage makes from its userDir."
		}
	}

	# A missing flag must not read as false: for the state folder, false deletes it whole
	foreach ($key in @("stateFolderExisted", "watcherLogExisted")) {
		if (-not ($data.$key -is [bool])) {
			return "its $key is not true or false."
		}
	}

	# Only the probes' own file names in Plugins, each with its backup when it was there before
	if (-not ($data.pluginFiles -is [array])) {
		return "its pluginFiles is not a list."
	}

	foreach ($entry in $data.pluginFiles) {
		if (-not ($entry.name -is [string]) -or $trackedFileNames -notcontains $entry.name) {
			return "its pluginFiles names `"$($entry.name)`", which is no probe's file."
		}

		if (-not ($entry.existedBefore -is [bool])) {
			return "its existedBefore for $($entry.name) is not true or false."
		}

		if ($entry.existedBefore -and -not (Test-Path -LiteralPath (Join-Path $backupFolder "$pluginsFolderName\$($entry.name)") -PathType Leaf)) {
			return "the backup of $($entry.name) is missing from $backupFolder."
		}
	}

	# Only paths inside SC4OptionsAPI, each file with its backup. Without the folder at the
	# stage, both lists go unused, as Restore removes the folder whole.
	if ($data.stateFolderExisted) {
		foreach ($key in @("stateFilesBefore", "stateFoldersBefore")) {
			if (-not ($data.$key -is [array])) {
				return "its $key is not a list."
			}

			foreach ($relativePath in $data.$key) {
				if (-not (Test-InsidePath $relativePath)) {
					return "its $key holds `"$relativePath`", which is no path inside $stateFolderName."
				}
			}
		}

		foreach ($relativePath in $data.stateFilesBefore) {
			if (-not (Test-Path -LiteralPath (Join-Path $backupFolder "$stateFolderName\$relativePath") -PathType Leaf)) {
				return "the backup of $stateFolderName\$relativePath is missing from $backupFolder."
			}
		}
	}

	if ($data.watcherLogExisted -and -not (Test-Path -LiteralPath (Join-Path $backupFolder $watcherLogName) -PathType Leaf)) {
		return "the backup of $watcherLogName is missing from $backupFolder."
	}

	return ""
}

# How a text ends its lines, as Show reports it: SC4 Options API keeps each file's own
function Get-LineEndingName([string]$text) {
	if ($text.Length -eq 0) {
		return "empty"
	}

	$crlfCount = [regex]::Matches($text, "`r`n").Count
	$lfCount = [regex]::Matches($text, "(?<!`r)`n").Count
	$name = if ($crlfCount -gt 0 -and $lfCount -gt 0) { "mixed line endings" } elseif ($crlfCount -gt 0) { "CRLF" } elseif ($lfCount -gt 0) { "LF" } else { "one line" }
	if (-not $text.EndsWith("`n")) {
		$name += ", no final newline"
	}

	return $name
}

# Prints a text file with its size and line endings, each line indented, or that there is none
function Show-TextFile([string]$title, [string]$path) {
	Write-Host ""
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		Write-Host "== ${title}: none"
		return
	}

	$bytes = [System.IO.File]::ReadAllBytes($path)
	$hasMark = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
	$text = [System.Text.Encoding]::UTF8.GetString($bytes)
	$markNote = if ($hasMark) { ", byte order mark" } else { "" }
	Write-Host "== $title ($($bytes.Length) bytes, $(Get-LineEndingName $text)$markNote)"

	# The split leaves an empty last piece after a final newline, which is no line
	$lines = $text.TrimStart([char]0xFEFF) -split "`r?`n"
	if ($text.EndsWith("`n")) {
		$lines = $lines[0..($lines.Count - 2)]
	}

	foreach ($line in $lines) {
		Write-Host "  $line"
	}
}

#// Entry Point

$actionCount = [int]$Stage.IsPresent + [int]$Restore.IsPresent + [int]$Show.IsPresent
if ($actionCount -ne 1) {
	throw "Give one of -Stage, -Show or -Restore."
}

# Refuse to run beside the game
#
# It holds the DLLs it loaded, may write the inis and the queue at any moment, and its
# loader may run whenever a file name changes in Plugins.
if (Test-GameRunning) {
	throw "SimCity 4 is running. Quit it first."
}

if ($Stage) {
	$problem = Get-UserFolderProblem $userDirectory
	if ($problem) {
		throw $problem
	}

	if (-not (Test-Path -LiteralPath $pluginsFolder -PathType Container)) {
		throw "Not found: $pluginsFolder"
	}

	foreach ($fileName in $shippedFiles) {
		if (-not (Test-Path -LiteralPath (Join-Path $BuildFolder $fileName) -PathType Leaf)) {
			throw "No $fileName in $BuildFolder. Build the probes first: bash tools/watcher-probe/build.sh"
		}
	}

	if ($WithDeclarations) {
		foreach ($fileName in $declarationFiles) {
			if (-not (Test-Path -LiteralPath (Join-Path $DeclarationFolder $fileName) -PathType Leaf)) {
				throw "No $fileName in $DeclarationFolder."
			}
		}
	}

	# One stage at a time, so no later backup takes an earlier stage's probes for the
	# player's own files
	$openManifest = Find-OpenManifest
	if ($openManifest) {
		throw "An earlier stage is not restored yet ($openManifest). Run -Restore first."
	}

	foreach ($name in $probeNames) {
		if (Test-Path -LiteralPath (Join-Path $pluginsFolder "$name.dll")) {
			throw "$name.dll is in $pluginsFolder already. Remove it, or run -Restore for the stage that put it there."
		}
	}

	# A queue, a write record or a close report from earlier play would be applied or shown at
	# the first start and mix with what the checks expect, so it has to be dealt with by hand
	# first
	foreach ($fileName in $sessionFileNames) {
		$path = Join-Path $stateFolder $fileName
		if (Test-Path -LiteralPath $path) {
			throw "$path exists, left by an earlier session. Look at it with -Show, then start and quit the game once, which applies or shows it, or move it away before staging."
		}
	}

	$backupFolder = Join-Path $BackupRoot (Get-Date -Format "yyyyMMdd-HHmmss")
	$manifestPath = Join-Path $backupFolder "manifest.json"

	# Back up every file with a probe's name that is in Plugins already
	$pluginFiles = @()
	foreach ($fileName in $trackedFileNames) {
		$path = Join-Path $pluginsFolder $fileName
		$doesExist = Test-Path -LiteralPath $path -PathType Leaf
		if ($doesExist) {
			Copy-TestFile $path (Join-Path $backupFolder "$pluginsFolderName\$fileName")
		}

		$pluginFiles += [ordered]@{ name = $fileName; existedBefore = $doesExist }
	}

	# Back up SC4 Options API's folder whole, noting what was in it, so Restore removes only
	# what the test made there
	$doesStateFolderExist = Test-Path -LiteralPath $stateFolder -PathType Container
	if ($doesStateFolderExist) {
		Copy-TestFolder $stateFolder (Join-Path $backupFolder $stateFolderName)
	}

	# Set the old WatcherProbe.log aside, so the test's timeline starts empty
	$doesWatcherLogExist = Test-Path -LiteralPath $watcherLogPath -PathType Leaf
	if ($doesWatcherLogExist) {
		Copy-TestFile $watcherLogPath (Join-Path $backupFolder $watcherLogName)
	}

	# Write the manifest before anything changes, so Restore can undo a stage cut short
	$manifestData = [ordered]@{
		format = 1
		stagedAt = (Get-Date).ToString("s")
		restoredAt = $null
		userDir = $userDirectory
		pluginsFolder = $pluginsFolder
		stateFolder = $stateFolder
		watcherLog = $watcherLogPath
		pluginFiles = $pluginFiles
		stateFolderExisted = $doesStateFolderExist
		stateFilesBefore = @(Get-RelativeFilePaths $stateFolder)
		stateFoldersBefore = @(Get-RelativeFolderPaths $stateFolder)
		watcherLogExisted = $doesWatcherLogExist
	}

	if ($PSCmdlet.ShouldProcess($manifestPath, "Write the manifest")) {
		if (-not (Test-Path -LiteralPath $backupFolder -PathType Container)) {
			New-Item -ItemType Directory -Path $backupFolder | Out-Null
		}

		$manifestData | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath -Encoding utf8NoBOM
	}

	# Stage the probes
	foreach ($fileName in $shippedFiles) {
		Copy-TestFile (Join-Path $BuildFolder $fileName) (Join-Path $pluginsFolder $fileName)
	}

	if ($WithDeclarations) {
		foreach ($fileName in $declarationFiles) {
			Copy-TestFile (Join-Path $DeclarationFolder $fileName) (Join-Path $pluginsFolder $fileName)
		}
	}

	Remove-TestItem $watcherLogPath
	Write-Timeline "staged the step 5 probes in ${pluginsFolder}: SC4Step5ProbeOn, SC4Step5ProbeOff (switched off in its ini), SC4Step5Plain and SC4Step5Failing"
	if ($WithDeclarations) {
		Write-Timeline "staged the step 6 declarations and SC4Step6Kinds.ini beside them"
	}
	if ($WhatIfPreference) {
		Write-Host "Nothing was changed (-WhatIf)."
		exit 0
	}

	Write-Host "Staged the step 5 probes in $pluginsFolder."
	Write-Host "Backup and manifest: $backupFolder"
	Write-Host "Put everything back with -Restore after the last run."
	exit 0
}

if ($Restore) {
	$manifestPath = if ($Manifest) { $Manifest } else { Find-OpenManifest }
	if (-not $manifestPath) {
		throw "No stage to restore under $BackupRoot."
	}

	$data = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
	if ($null -ne $data.restoredAt) {
		throw "$manifestPath was restored already, at $($data.restoredAt)."
	}

	# The manifest's own user folder counts, not this run's -UserDir, which may differ. The
	# manifest is a file anyone can edit, so it is checked whole before anything changes, and
	# every path acted on below is built from its checked user folder as Stage built it, never
	# taken from the manifest's own path fields.
	$backupFolder = Split-Path $manifestPath -Parent
	$problem = Get-ManifestProblem $data $backupFolder
	if ($problem) {
		throw "$manifestPath cannot be restored: $problem Nothing was changed."
	}

	$restoredUserDirectory = $data.userDir.TrimEnd("\", "/")
	$restoredPluginsFolder = Join-Path $restoredUserDirectory $pluginsFolderName
	$restoredStateFolder = Join-Path $restoredUserDirectory $stateFolderName
	$restoredWatcherLog = Join-Path $restoredUserDirectory $watcherLogName
	$afterFolder = Join-Path $backupFolder "after"

	# Keep what the test left, for the record, before anything is put back
	foreach ($entry in $data.pluginFiles) {
		$path = Join-Path $restoredPluginsFolder $entry.name
		if (Test-Path -LiteralPath $path -PathType Leaf) {
			Copy-TestFile $path (Join-Path $afterFolder "$pluginsFolderName\$($entry.name)")
		}
	}

	if (Test-Path -LiteralPath $restoredStateFolder -PathType Container) {
		Copy-TestFolder $restoredStateFolder (Join-Path $afterFolder $stateFolderName)
	}

	if (Test-Path -LiteralPath $restoredWatcherLog -PathType Leaf) {
		Copy-TestFile $restoredWatcherLog (Join-Path $afterFolder $watcherLogName)
	}

	# Plugins: files the stage found go back as they were, the rest of the probes' names go
	foreach ($entry in $data.pluginFiles) {
		$path = Join-Path $restoredPluginsFolder $entry.name
		if ($entry.existedBefore) {
			$backup = Join-Path $backupFolder "$pluginsFolderName\$($entry.name)"
			if (-not (Test-SameFile $backup $path)) {
				Copy-TestFile $backup $path
			}
		}
		else {
			Remove-TestItem $path
		}
	}

	# SC4 Options API's folder: gone when the stage found none; otherwise every file the test
	# made removed (Pending.ini, Writing.ini, LastClose.ini, the backups), every file it changed
	# copied back, and the folders it made removed once empty
	if (-not $data.stateFolderExisted) {
		Remove-TestItem $restoredStateFolder
	}
	else {
		$filesBefore = @($data.stateFilesBefore)
		$foldersBefore = @($data.stateFoldersBefore)
		foreach ($relativePath in @(Get-RelativeFilePaths $restoredStateFolder)) {
			if ($filesBefore -notcontains $relativePath) {
				Remove-TestItem (Join-Path $restoredStateFolder $relativePath)
			}
		}

		foreach ($relativePath in $filesBefore) {
			$backup = Join-Path $backupFolder "$stateFolderName\$relativePath"
			$path = Join-Path $restoredStateFolder $relativePath
			if (-not (Test-SameFile $backup $path)) {
				Copy-TestFile $backup $path
			}
		}

		# Deepest first, so a folder emptied of its own new folders goes too
		$newFolders = @(Get-RelativeFolderPaths $restoredStateFolder) | Where-Object { $foldersBefore -notcontains $_ } | Sort-Object Length -Descending
		foreach ($relativePath in $newFolders) {
			$path = Join-Path $restoredStateFolder $relativePath
			if (-not (Get-ChildItem -LiteralPath $path -Force | Select-Object -First 1)) {
				Remove-TestItem $path
			}
		}
	}

	# WatcherProbe.log as it was, or gone when there was none
	if ($data.watcherLogExisted) {
		Copy-TestFile (Join-Path $backupFolder $watcherLogName) $restoredWatcherLog
	}
	else {
		Remove-TestItem $restoredWatcherLog
	}

	# Mark the stage restored, so the next -Stage may run
	if ($PSCmdlet.ShouldProcess($manifestPath, "Mark the stage restored")) {
		$data.restoredAt = (Get-Date).ToString("s")
		$data | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifestPath -Encoding utf8NoBOM
	}

	if ($WhatIfPreference) {
		Write-Host "Nothing was changed (-WhatIf)."
		exit 0
	}

	Write-Host "Restored $restoredPluginsFolder and $restoredStateFolder as the stage found them."
	Write-Host "What the test left: $afterFolder"
	exit 0
}

# Show: the probes' files first, then SC4 Options API's queue, journal, close report and
# backups, then the end of the timeline
Write-Host "Probes in ${pluginsFolder}:"
$probeFileCount = 0
foreach ($fileName in $trackedFileNames) {
	$path = Join-Path $pluginsFolder $fileName
	if (Test-Path -LiteralPath $path -PathType Leaf) {
		$item = Get-Item -LiteralPath $path
		Write-Host ("  {0} ({1} bytes, {2:yyyy-MM-dd HH:mm:ss})" -f $item.Name, $item.Length, $item.LastWriteTime)
		$probeFileCount += 1
	}
}

if ($probeFileCount -eq 0) {
	Write-Host "  none"
}

foreach ($name in $probeNames) {
	foreach ($suffix in @(".ini", "_sc4pacnew.ini")) {
		$path = Join-Path $pluginsFolder "$name$suffix"
		if (Test-Path -LiteralPath $path -PathType Leaf) {
			Show-TextFile "$name$suffix" $path
		}
	}
}

# The step 6 values file and sc4pac's copy of it, when staged; the declarations never change
foreach ($fileName in @("SC4Step6Kinds.ini", "SC4Step6Kinds_sc4pacnew.ini")) {
	$path = Join-Path $pluginsFolder $fileName
	if (Test-Path -LiteralPath $path -PathType Leaf) {
		Show-TextFile $fileName $path
	}
}

Show-TextFile "SC4OptionsAPI\Pending.ini" (Join-Path $stateFolder "Pending.ini")
Show-TextFile "SC4OptionsAPI\Writing.ini" (Join-Path $stateFolder "Writing.ini")

# What the last close kept for the next start's page, and a queue set aside as unreadable,
# shown only when there, as neither is part of a run that went as planned
foreach ($fileName in @("LastClose.ini", "Pending.unreadable.ini")) {
	$path = Join-Path $stateFolder $fileName
	if (Test-Path -LiteralPath $path -PathType Leaf) {
		Show-TextFile "SC4OptionsAPI\$fileName" $path
	}
}

Write-Host ""
$backupsFolder = Join-Path $stateFolder "Backups"
$backupPaths = @(Get-RelativeFilePaths $backupsFolder)
if ($backupPaths.Count -eq 0) {
	Write-Host "== SC4OptionsAPI\Backups: none"
}
else {
	Write-Host "== SC4OptionsAPI\Backups:"
	foreach ($relativePath in ($backupPaths | Sort-Object)) {
		$item = Get-Item -LiteralPath (Join-Path $backupsFolder $relativePath)
		Write-Host ("  {0} ({1} bytes, {2:yyyy-MM-dd HH:mm:ss})" -f $relativePath, $item.Length, $item.LastWriteTime)
	}
}

Write-Host ""
if (Test-Path -LiteralPath $watcherLogPath -PathType Leaf) {
	Write-Host "== WatcherProbe.log, last $TailLines lines:"
	foreach ($line in Get-Content -LiteralPath $watcherLogPath -Tail $TailLines) {
		Write-Host "  $line"
	}
}
else {
	Write-Host "== WatcherProbe.log: none"
}

$openManifest = Find-OpenManifest
if ($openManifest) {
	Write-Host ""
	Write-Host "Staged, not restored yet: $openManifest"
}
