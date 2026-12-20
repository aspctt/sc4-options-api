# Stages the step 7 test mods in the test user folder's Plugins for the in-game checks of
# docs/mod-options.md 9, step 7, collects what each run leaves, and puts everything back after
# the last run:
#
#   pwsh -NoProfile -File tools/stage-step7.ps1 -Stage [-DoeBuild Original] [-WithGameAutoSave]
#   pwsh -NoProfile -File tools/run-sc4.ps1 -Label <name> [-Seconds 900 -NoStopAtReport]
#   pwsh -NoProfile -File tools/stage-step7.ps1 -Collect -Label <name>    after each run
#   pwsh -NoProfile -File tools/stage-step7.ps1 -Show                     at any time
#   pwsh -NoProfile -File tools/stage-step7.ps1 -SwapDoe Original         between runs
#   pwsh -NoProfile -File tools/stage-step7.ps1 -Restore                  after the last run
#
# The mods are SCD3D11 0.5.0, Query UI Hooks 2.7.1, Render Services 0.9.2 and Department of
# Efficiency 1.0.3 in one of its two builds. Stage checks each DLL's SHA-256 before it copies
# anything, and refuses a mod whose DLL is in the game's own Plugins folder already: such a mod
# is tested where it is, never copied into the test Plugins as well (docs/mod-options.md 9).
# Two inis change on the way in. SCD3D11.ini gets UpdateCheck=off, so no run asks GitHub or
# opens an update dialog over the checks. SC4RenderServices.ini is built from the 0.9.2 text in
# CRLF, as its installer writes it, with ShowDemoPanel=true, so there is a panel to see the
# scale on, and CheckForUpdates=false. Render Services' DLL is read from the user's main Plugins
# folder, which this script never writes to.
#
# Stage first copies what the runs may add or change to logs/step7/<timestamp>/, with a
# manifest: any file in Plugins with a test mod's name, the user folder's SC4OptionsAPI, Logs
# and Regions folders whole, SC4OptionsAPI Preferences.ini, SimCity 4.cfg and Render Services'
# log in Documents. -WithGameAutoSave also keeps the game's own SC4AutoSave.ini, for the checks
# that change it through the Mod Options window.
#
# Collect copies a run's logs (the user folder's Logs, Query UI Hooks' log beside its DLL,
# SC4AutoSave's in the game's Plugins, Render Services' in Documents), the four mods' inis,
# SC4AutoSave.ini, and Pending.ini, Writing.ini and LastClose.ini when there, into the stage's
# runs\<label>\. tools/run-sc4.ps1 keeps SC4OptionsAPI.log itself, as
# logs/SC4OptionsAPI-<time>-<label>.log, so give both the same label.
#
# SwapDoe puts the other Department of Efficiency build's DLL, .dat and ini in Plugins between
# runs, keeping the ini it replaces in the stage's swaps\ for the record. Restore does not
# depend on it: it puts back what the stage found either way.
#
# Restore keeps every file the runs added or changed in <backup>\after\ for the record, then
# makes everything Stage backed up exactly as it was: files with a mod's name in Plugins
# removed or copied back; in the three folders, files and folders added since removed and
# files changed or gone copied back (a folder the stage did not find is removed whole); the two
# user files and the Documents log copied back or removed. With -WithGameAutoSave at the stage,
# it copies SC4AutoSave.ini back and confirms its hash, the one write this script makes in the
# game's folder. It checks the whole manifest before it changes anything, as the manifest is a
# file anyone can edit: the paths in the user folder are rebuilt from the manifest's user folder
# and this script's own names, Render Services' Documents log and the game's SC4AutoSave.ini come
# from this run's -DocumentsLogPath and -GamePluginsDir, and a manifest whose paths differ from
# any of these, or that names any other file or a path outside those folders, is refused.
#
# Show prints the inis' sizes, line endings and hashes, the lines the checks look at,
# Pending.ini and Writing.ini, the renderer choice and which Department of Efficiency build is
# staged.
#
# Stage, SwapDoe and Restore refuse to run while SimCity 4 is running. Collect and Show write
# nowhere but the stage's folder, so they may run beside the game, as some checks wait for game
# days in a running city. A user folder whose Plugins folder is the game's own, or the user's
# main one, is refused. -WhatIf shows what any action would do without doing it.

[CmdletBinding(SupportsShouldProcess = $true)]
param(
	# What to do; exactly one of these four or -SwapDoe
	[switch]$Stage,
	[switch]$Collect,
	[switch]$Show,
	[switch]$Restore,

	# Puts this Department of Efficiency build in Plugins in place of the staged one, between
	# runs of an open stage
	[ValidateSet("Attested", "Original")]
	[string]$SwapDoe = "",

	# Stage only: which of the two Department of Efficiency 1.0.3 builds in
	# external-files/step7/extracted/ goes into Plugins
	[ValidateSet("Attested", "Original")]
	[string]$DoeBuild = "Attested",

	# Stage only: also back up the game's own SC4AutoSave.ini, for the checks that change it
	[switch]$WithGameAutoSave,

	# Collect only: the run's name, which names its folder under the stage's runs\
	[string]$Label = "",

	# The game's user folder, as tools/run-sc4.ps1 starts the game with -UserDir. Its Plugins
	# folder gets the mods.
	[string]$UserDir = "S:\SimCity4Data\_ModdingData",

	# The game's own Plugins folder, only read but for SC4AutoSave.ini (see -WithGameAutoSave)
	[string]$GamePluginsDir = "S:\SteamLibrary\steamapps\common\SimCity 4 Deluxe\Plugins",

	# Render Services' DLL, copied from the user's main Plugins folder, which is only read
	[string]$RenderServicesDll = "S:\SimCity4Data\Plugins\SC4RenderServices.dll",

	# Where the other mods' files are, under external-files/: the repository
	[string]$SourceRoot = (Split-Path $PSScriptRoot -Parent),

	# Render Services' log. Its Logger.cpp puts it in USERPROFILE's Documents\SimCity 4, not in
	# the folder Windows reports as Documents, which differs once that one is moved elsewhere,
	# as it is on this machine.
	[string]$DocumentsLogPath = (Join-Path $env:USERPROFILE "Documents\SimCity 4\SC4RenderServices.log"),

	# Where Stage keeps its backups and manifest, one folder per stage
	[string]$BackupRoot = (Join-Path (Split-Path $PSScriptRoot -Parent) "logs\step7"),

	# The manifest Collect, SwapDoe and Restore work from; by default the newest one not
	# restored yet
	[string]$Manifest = "",

	# The process Stage, SwapDoe and Restore refuse to run beside
	[string]$GameProcessName = "SimCity 4"
)

$ErrorActionPreference = "Stop"

#// Constants

# The names of what the test works with inside a user folder. Every action builds its paths
# from these, so Restore acts only where Stage could have put something.
$pluginsFolderName = "Plugins"
$stateFolderName = "SC4OptionsAPI"
$logsFolderName = "Logs"

# The folders Stage backs up whole and Restore makes exactly as they were: SC4 Options API's
# own (its queue, journal, close report and backups), the one SCD3D11 and Department of
# Efficiency log to, and the cities the runs play and save
$wholeFolderNames = @($stateFolderName, $logsFolderName, "Regions")

# The user folder's files a run rewrites: SC4 Options API's preferences, the renderer choice
# among them, and the game's own settings
$preferencesFileName = "SC4OptionsAPI Preferences.ini"
$userFileNames = @($preferencesFileName, "SimCity 4.cfg")

# What lies outside the user folder, and the folders the stage keeps it in
$autoSaveIniName = "SC4AutoSave.ini"
$autoSaveLogName = "SC4AutoSave.log"
$documentsLogName = "SC4RenderServices.log"
$documentsRecordFolderName = "Documents"
$gameRecordFolderName = "GamePlugins"

$modNames = @("SCD3D11", "SC4QueryUIHooks", "SC4RenderServices", "DepartmentEfficiency")

# Every file with a mod's name a run may add or change in Plugins: the DLL, the .dat beside
# it, its ini (shipped, or created by SC4 Options API when a mod without one is switched off),
# sc4pac's copy of that ini, a declaration file and the log Query UI Hooks writes beside its
# DLL, plus the window layout Render Services saves there and the list of shortages Department
# of Efficiency has told the player about, which it writes beside its DLL once a city runs (left
# behind by the first real Restore, 2026-12-20, before it was named here)
$trackedSuffixes = @(".dll", ".dat", ".ini", "_sc4pacnew.ini", ".OptionsAPI.ini", ".log")
$trackedFileNames = @(foreach ($name in $modNames) { foreach ($suffix in $trackedSuffixes) { "$name$suffix" } }) + "SC4RenderServices_layout.ini" + "DepartmentEfficiency.told.txt"

# SC4 Options API's files that a test must not start with: the queue and the write record are
# applied at the first start, and what the last close found is shown on its page, so each
# would mix with what the checks expect
$sessionFileNames = @("Pending.ini", "Writing.ini", "LastClose.ini")

# The sources, and the SHA-256 of each DLL the checks were planned with
$scd3d11Folder = Join-Path $SourceRoot "external-files\SCD3D11-v0.5.0"
$scd3d11Sha256 = "f82b26679cc4b0674efcde2fe5e02c681d39513d805f89b1a5bab768cbefb880"
$queryUIHooksFolder = Join-Path $SourceRoot "external-files\step7\extracted\query-ui-hooks"
$queryUIHooksSha256 = "6939ecd2a95c22edbee8b3080a755d58223845ecf0756d8c262101a229be5fbc"
$renderServicesSha256 = "c69ccd401aa476863d31724ee81cc2cd9ab5f364a6093af603624f25e7c639b9"

# Render Services' ini as its 0.9.2 tag has it, in LF as the clone checks it out
$renderServicesIniSource = Join-Path $SourceRoot "external-files\phase3-research\work\clones\sc4-render-services\SC4RenderServices.ini"

$doeFolders = [ordered]@{
	Attested = (Join-Path $SourceRoot "external-files\step7\extracted\doe-attested")
	Original = (Join-Path $SourceRoot "external-files\step7\extracted\doe-original")
}

$doeSha256 = [ordered]@{
	Attested = "1b7a1b86c648f5b85e4ab7074af44435c8605e46f58743a9ac25aa6af06ce25d"
	Original = "aa77ed355c54f92ebf6b84170ea93bc2249a72f4be48e3f635806fb8e54bf693"
}

# This run's paths. Stage and Show use them; Collect, SwapDoe and Restore build theirs from the
# stage's own user folder instead, which may differ.
$userDirectory = $UserDir.TrimEnd("\", "/")
$pluginsFolder = Join-Path $userDirectory $pluginsFolderName
$stateFolder = Join-Path $userDirectory $stateFolderName
$gameAutoSaveIniPath = Join-Path $GamePluginsDir $autoSaveIniName

# The lines Show picks out of each ini: what the step 7 checks change and then look for
$keyLineChecks = @(
	@{ Title = "SCD3D11.ini"; Path = (Join-Path $pluginsFolder "SCD3D11.ini"); Section = "SCD3D11"; KeyNames = @("LiveShadows", "VSync", "MaxFPS") }
	@{ Title = "SC4QueryUIHooks.ini"; Path = (Join-Path $pluginsFolder "SC4QueryUIHooks.ini"); Section = "QueryUIHooks"; KeyNames = @("EnableOccupantQuerySounds", "LogBuildingPluginPath") }
	@{ Title = "SC4RenderServices.ini"; Path = (Join-Path $pluginsFolder "SC4RenderServices.ini"); Section = "SC4RenderServices"; KeyNames = @("UIScale", "FontSize", "Theme") }
	@{ Title = "DepartmentEfficiency.ini"; Path = (Join-Path $pluginsFolder "DepartmentEfficiency.ini"); Section = "AutoFinance"; KeyNames = @("Mode", "EducationReservePercent") }
	@{ Title = "DepartmentEfficiency.ini"; Path = (Join-Path $pluginsFolder "DepartmentEfficiency.ini"); Section = "LotDemolition"; KeyNames = @("Mode", "DemolishAbandoned", "AbandonedZones", "AbandonedReasons") }
	@{ Title = "Game Plugins\$autoSaveIniName"; Path = $gameAutoSaveIniPath; Section = "AutoSave"; KeyNames = @("IntervalInMinutes") }
	@{ Title = $preferencesFileName; Path = (Join-Path $userDirectory $preferencesFileName); Section = "Graphics"; KeyNames = @("Renderer") }
)

# How Restore's summary names each kind of step, as a noun it counts, in the order it lists them
$stepKindNouns = [ordered]@{
	Changed = "changed file"
	Missing = "deleted file"
	Added = "added file"
	MissingFolder = "deleted folder"
	AddedFolder = "added folder"
}

#// Private Functions

# A full path without a trailing separator, for comparing paths as text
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

# Whether two paths name the same place as text, ignoring case as Windows does
function Test-SamePath([string]$first, [string]$second) {
	return [string]::Equals((Get-FullPath $first), (Get-FullPath $second), [System.StringComparison]::OrdinalIgnoreCase)
}

# Whether two paths name the same folder once links are followed
function Test-SameFolder([string]$first, [string]$second) {
	return [string]::Equals((Get-RealFolder $first), (Get-RealFolder $second), [System.StringComparison]::OrdinalIgnoreCase)
}

# Why the test must not use a user folder, or an empty text when it may: its Plugins folder,
# links followed, must be neither the game's own nor the user's main one that Render Services'
# DLL is read from, nor may the folder be a game install itself
function Get-UserFolderProblem([string]$userFolder) {
	$plugins = Join-Path $userFolder $pluginsFolderName
	if (Test-SameFolder $plugins $GamePluginsDir) {
		return "$plugins is the game's own Plugins folder, which this script never stages in."
	}

	if (Test-SameFolder $plugins (Split-Path $RenderServicesDll -Parent)) {
		return "$plugins is the folder Render Services' DLL is read from, which this script never writes to."
	}

	if (Test-Path -LiteralPath (Join-Path $userFolder "Apps\SimCity 4.exe") -PathType Leaf) {
		return "$userFolder holds the game itself, so its Plugins folder is the game's own, which this script never stages in."
	}

	return ""
}

# Whether the game is running, which would hold the mods and write the files any moment
function Test-GameRunning {
	return $null -ne (Get-Process -Name $GameProcessName -ErrorAction SilentlyContinue)
}

# A file's bytes, read while another process may hold it open for writing, as the game holds
# its logs. The comma keeps PowerShell from unrolling the array into single bytes on the way
# out, here and wherever a function returns bytes.
function Read-SharedBytes([string]$path) {
	$share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
	$stream = [System.IO.File]::Open($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, $share)
	try {
		$memory = [System.IO.MemoryStream]::new()
		$stream.CopyTo($memory)
		return , $memory.ToArray()
	}
	finally {
		$stream.Dispose()
	}
}

# Bytes' SHA-256 in hexadecimal
function Get-Sha256Text([byte[]]$bytes) {
	return [Convert]::ToHexString([System.Security.Cryptography.SHA256]::HashData($bytes))
}

# Makes the folder a file is about to go into, and the folders above it, when missing.
# CreateDirectory takes the path as it is, where New-Item would read brackets as a wildcard.
function New-ParentFolder([string]$path) {
	[System.IO.Directory]::CreateDirectory((Split-Path $path -Parent)) | Out-Null
}

# Copies a file, making the folders above its new place first
function Copy-TestFile([string]$source, [string]$destination) {
	if (-not $PSCmdlet.ShouldProcess($destination, "Copy $source")) {
		return
	}

	# -Force copies over a read-only file too, which a check may leave behind
	New-ParentFolder $destination
	Copy-Item -LiteralPath $source -Destination $destination -Force
}

# Copies a whole folder to a new place, which must not exist yet: Copy-Item puts a folder
# inside one that exists rather than over it
function Copy-TestFolder([string]$source, [string]$destination) {
	if (-not $PSCmdlet.ShouldProcess($destination, "Copy the folder $source")) {
		return
	}

	New-ParentFolder $destination
	Copy-Item -LiteralPath $source -Destination $destination -Recurse -Force
}

# Copies a file another process may hold open for writing, as Collect does beside the game
function Copy-SharedFile([string]$source, [string]$destination) {
	if (-not $PSCmdlet.ShouldProcess($destination, "Copy $source")) {
		return
	}

	New-ParentFolder $destination
	[System.IO.File]::WriteAllBytes($destination, (Read-SharedBytes $source))
}

# Writes bytes as a file, making the folders above it first
function Write-TestBytes([string]$path, [byte[]]$bytes) {
	if (-not $PSCmdlet.ShouldProcess($path, "Write $($bytes.Length) bytes")) {
		return
	}

	# WriteAllBytes refuses a read-only file, which a check may leave behind, so the flag goes
	# first, as Copy-Item -Force clears it for Copy-TestFile; SwapDoe would otherwise stop with
	# the DLL swapped and the ini not
	New-ParentFolder $path
	if (Test-Path -LiteralPath $path -PathType Leaf) {
		(Get-Item -LiteralPath $path -Force).IsReadOnly = $false
	}

	[System.IO.File]::WriteAllBytes($path, $bytes)
}

# Makes a folder the stage found and a run deleted
function New-TestFolder([string]$path) {
	if (-not $PSCmdlet.ShouldProcess($path, "Make the folder")) {
		return
	}

	[System.IO.Directory]::CreateDirectory($path) | Out-Null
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

# Deletes a folder a run made, once nothing is left in it. Anything still there is no file
# the manifest knows, so it stays, and the folder with it.
function Remove-EmptyTestFolder([string]$path) {
	if (-not (Test-Path -LiteralPath $path -PathType Container)) {
		return
	}

	# Under -WhatIf the files queued for removal are still there, so the folder is reported as
	# going once they have gone rather than left out of what Restore would do
	if (Get-ChildItem -LiteralPath $path -Force | Select-Object -First 1) {
		if ($WhatIfPreference) {
			$null = $PSCmdlet.ShouldProcess($path, "Remove once the files in it are removed")
		}

		return
	}

	Remove-TestItem $path
}

# Whether two files hold the same bytes and the same read-only flag, so a file a check made
# read-only counts as changed; a missing one never matches
function Test-SameFile([string]$first, [string]$second) {
	if (-not (Test-Path -LiteralPath $first -PathType Leaf) -or -not (Test-Path -LiteralPath $second -PathType Leaf)) {
		return $false
	}

	# Size and flag first, which settle most changed files without reading them
	$firstItem = Get-Item -LiteralPath $first -Force
	$secondItem = Get-Item -LiteralPath $second -Force
	if ($firstItem.Length -ne $secondItem.Length -or $firstItem.IsReadOnly -ne $secondItem.IsReadOnly) {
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

# A manifest's data. One that is no JSON stops the action, as nothing in it can be trusted.
function Read-Manifest([string]$path) {
	try {
		return Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
	}
	catch {
		throw "$path is no manifest this script can read: $($_.Exception.Message)"
	}
}

# Writes a manifest's data as JSON
function Write-Manifest($data, [string]$path, [string]$operation) {
	if (-not $PSCmdlet.ShouldProcess($path, $operation)) {
		return
	}

	New-ParentFolder $path
	$data | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $path -Encoding utf8NoBOM
}

# The newest manifest under BackupRoot not restored yet, or null
function Find-OpenManifest {
	if (-not (Test-Path -LiteralPath $BackupRoot -PathType Container)) {
		return $null
	}

	# Stage folders are named by their time, so the newest sorts first
	foreach ($folder in (Get-ChildItem -LiteralPath $BackupRoot -Directory | Sort-Object Name -Descending)) {
		$manifestPath = Join-Path $folder.FullName "manifest.json"
		if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
			continue
		}

		if ($null -eq (Read-Manifest $manifestPath).restoredAt) {
			return $manifestPath
		}
	}

	return $null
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

# Why a manifest must not be acted on, or an empty text when it may. Stage writes every path
# in it from the user folder and this script's names, and lists only the mods' file names in
# Plugins, so anything else was edited or damaged since. Acting on it anyway could delete or
# overwrite files far from the test's, such as the game's own Plugins folder or the user's
# cities, so it is checked whole before anything changes, the backups to copy back included.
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

	$expectedPlugins = Join-Path $userFolder $pluginsFolderName
	if (-not ($data.pluginsFolder -is [string]) -or -not (Test-SamePath $data.pluginsFolder $expectedPlugins)) {
		return "its pluginsFolder is not $expectedPlugins, the one Stage makes from its userDir."
	}

	# The build is only reported and the swaps only kept for the record, but a manifest that
	# says something else was not written by this script
	if (-not ($data.doeBuild -is [string]) -or $doeSha256.Keys -notcontains $data.doeBuild) {
		return "its doeBuild is neither Attested nor Original."
	}

	if (-not ($data.doeSwaps -is [array])) {
		return "its doeSwaps is not a list."
	}

	# Only the mods' own file names in Plugins, each with its backup when it was there before
	if (-not ($data.pluginFiles -is [array])) {
		return "its pluginFiles is not a list."
	}

	foreach ($entry in $data.pluginFiles) {
		if (-not ($entry.name -is [string]) -or $trackedFileNames -notcontains $entry.name) {
			return "its pluginFiles names `"$($entry.name)`", which is no test mod's file."
		}

		if (-not ($entry.existedBefore -is [bool])) {
			return "its existedBefore for $($entry.name) is not true or false."
		}

		if ($entry.existedBefore -and -not (Test-Path -LiteralPath (Join-Path $backupFolder "$pluginsFolderName\$($entry.name)") -PathType Leaf)) {
			return "the backup of $($entry.name) is missing from $backupFolder."
		}
	}

	# Only paths inside each whole folder, each file with its backup. Without the folder at the
	# stage, its lists go unused, as Restore removes the folder whole.
	foreach ($name in $wholeFolderNames) {
		$record = $data.folders.$name
		$expectedPath = Join-Path $userFolder $name
		if ($null -eq $record -or -not ($record.path -is [string]) -or -not (Test-SamePath $record.path $expectedPath)) {
			return "its folders.$name.path is not $expectedPath, the one Stage makes from its userDir."
		}

		# A missing flag must not read as false, which removes the folder whole
		if (-not ($record.existed -is [bool])) {
			return "its folders.$name.existed is not true or false."
		}

		if (-not $record.existed) {
			continue
		}

		foreach ($key in @("files", "folders")) {
			if (-not ($record.$key -is [array])) {
				return "its folders.$name.$key is not a list."
			}

			foreach ($relativePath in $record.$key) {
				if (-not (Test-InsidePath $relativePath)) {
					return "its folders.$name.$key holds `"$relativePath`", which is no path inside $name."
				}
			}
		}

		foreach ($relativePath in $record.files) {
			if (-not (Test-Path -LiteralPath (Join-Path $backupFolder "$name\$relativePath") -PathType Leaf)) {
				return "the backup of $name\$relativePath is missing from $backupFolder."
			}
		}
	}

	foreach ($name in $userFileNames) {
		$record = $data.userFiles.$name
		$expectedPath = Join-Path $userFolder $name
		if ($null -eq $record -or -not ($record.path -is [string]) -or -not (Test-SamePath $record.path $expectedPath)) {
			return "its userFiles.`"$name`".path is not $expectedPath, the one Stage makes from its userDir."
		}

		if (-not ($record.existed -is [bool])) {
			return "its userFiles.`"$name`".existed is not true or false."
		}

		if ($record.existed -and -not (Test-Path -LiteralPath (Join-Path $backupFolder $name) -PathType Leaf)) {
			return "the backup of $name is missing from $backupFolder."
		}
	}

	# The Documents log is not in the user folder, so it has to be this run's -DocumentsLogPath,
	# whose file name the entry point has checked already
	$record = $data.documentsLog
	if ($null -eq $record -or -not ($record.path -is [string]) -or -not (Test-SamePath $record.path $DocumentsLogPath)) {
		return "its documentsLog.path is not $DocumentsLogPath, this run's -DocumentsLogPath."
	}

	foreach ($key in @("existed", "folderExisted")) {
		if (-not ($record.$key -is [bool])) {
			return "its documentsLog.$key is not true or false."
		}
	}

	if ($record.existed -and -not (Test-Path -LiteralPath (Join-Path $backupFolder "$documentsRecordFolderName\$documentsLogName") -PathType Leaf)) {
		return "the backup of $documentsLogName is missing from $backupFolder."
	}

	# The game's SC4AutoSave.ini, the one file Restore may write in the game's folder: this
	# run's -GamePluginsDir, and a backup that still has the hash Stage took
	if (-not ($data.withGameAutoSave -is [bool])) {
		return "its withGameAutoSave is not true or false."
	}

	if ($data.withGameAutoSave) {
		$record = $data.gameAutoSaveIni
		if ($null -eq $record -or -not ($record.path -is [string]) -or -not (Test-SamePath $record.path $gameAutoSaveIniPath)) {
			return "its gameAutoSaveIni.path is not $gameAutoSaveIniPath, the one this run's -GamePluginsDir gives."
		}

		if (-not ($record.sha256 -is [string]) -or $record.sha256 -notmatch "^[0-9A-Fa-f]{64}$") {
			return "its gameAutoSaveIni.sha256 is no SHA-256."
		}

		$backup = Join-Path $backupFolder "$gameRecordFolderName\$autoSaveIniName"
		if (-not (Test-Path -LiteralPath $backup -PathType Leaf)) {
			return "the backup of $autoSaveIniName is missing from $backupFolder."
		}

		if ((Get-FileHash -LiteralPath $backup).Hash -ne $record.sha256) {
			return "the backup of $autoSaveIniName in $backupFolder no longer has the SHA-256 Stage took."
		}
	}

	return ""
}

# The stage Collect, SwapDoe and Restore work on, its manifest read and checked whole first:
# -Manifest, else the newest stage not restored yet
function Read-OpenStage {
	$manifestPath = if ($Manifest) { (Resolve-Path -LiteralPath $Manifest).ProviderPath } else { Find-OpenManifest }
	if (-not $manifestPath) {
		throw "No open stage under $BackupRoot. Run -Stage first."
	}

	$data = Read-Manifest $manifestPath
	if ($null -ne $data.restoredAt) {
		throw "$manifestPath was restored already, at $($data.restoredAt)."
	}

	# The manifest's own user folder counts, not this run's -UserDir, which may differ. Every
	# path acted on is built from its checked user folder as Stage built it, never taken from
	# the manifest's own path fields.
	$backupFolder = Split-Path $manifestPath -Parent
	$problem = Get-ManifestProblem $data $backupFolder
	if ($problem) {
		throw "$manifestPath fails its check: $problem Nothing was changed."
	}

	return [pscustomobject]@{
		ManifestPath = $manifestPath
		BackupFolder = $backupFolder
		Data = $data
		UserFolder = $data.userDir.TrimEnd("\", "/")
	}
}

# A source file's bytes; a missing one stops the action before anything is written
function Read-SourceFile([string]$path) {
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		throw "Not found: $path. Nothing was changed."
	}

	$bytes = [System.IO.File]::ReadAllBytes($path)
	return , $bytes
}

# A DLL's bytes, once its SHA-256 is the one of the build the checks were planned with
function Read-CheckedDll([string]$path, [string]$expectedSha256, [string]$buildName) {
	$bytes = Read-SourceFile $path
	$sha256 = Get-Sha256Text $bytes
	if ($sha256 -ne $expectedSha256) {
		throw "$path has SHA-256 $sha256, not $($expectedSha256.ToUpperInvariant()) of $buildName. Nothing was changed."
	}

	return , $bytes
}

# A text with one whole line swapped for another. The line must be there exactly once: not
# finding it, or finding it twice, means a file other than the one the checks were planned with.
function Set-ExactLine([string]$text, [string]$line, [string]$newLine, [string]$sourcePath) {
	# A whole line only, so a comment that quotes it is left alone; CRLF and LF both end it
	$found = [regex]::Matches($text, "(?m)^" + [regex]::Escape($line) + "(?=\r?\n|\z)")
	if ($found.Count -ne 1) {
		throw "The line $line is in $sourcePath $($found.Count) times, not once. Nothing was changed."
	}

	$match = $found[0]
	return $text.Substring(0, $match.Index) + $newLine + $text.Substring($match.Index + $match.Length)
}

# A file Stage or SwapDoe copies into Plugins: its name there, its bytes and a note for the summary
function New-StagedFile([string]$name, [byte[]]$bytes, [string]$note) {
	return [pscustomobject]@{ Name = $name; Bytes = $bytes; Note = $note }
}

# The three files of a Department of Efficiency build, its DLL checked by hash, the .dat and
# ini as released
function Read-DoeFiles([string]$build) {
	$folder = $doeFolders[$build]
	$dllBytes = Read-CheckedDll (Join-Path $folder "DepartmentEfficiency.dll") $doeSha256[$build] "Department of Efficiency 1.0.3 ($build)"
	return @(
		New-StagedFile "DepartmentEfficiency.dll" $dllBytes "Department of Efficiency 1.0.3, $build build"
		New-StagedFile "DepartmentEfficiency.dat" (Read-SourceFile (Join-Path $folder "DepartmentEfficiency.dat")) "as released"
		New-StagedFile "DepartmentEfficiency.ini" (Read-SourceFile (Join-Path $folder "DepartmentEfficiency.ini")) "as released"
	)
}

# Every file Stage copies into Plugins, read and checked before anything is written: a DLL
# that is missing or not the expected build, or an ini line to change that is not there
# exactly once, stops the stage. The inis are edited as Latin-1 text, which maps each byte to
# one character and back, so every other byte and the file's own line endings stay as they are.
function Read-StagedFiles([string]$build) {
	$files = [System.Collections.Generic.List[object]]::new()

	# SCD3D11 0.5.0, its update check off, so no run asks GitHub or opens the update dialog
	$scd3d11Ini = [System.Text.Encoding]::Latin1.GetString((Read-SourceFile (Join-Path $scd3d11Folder "SCD3D11.ini")))
	$scd3d11Ini = Set-ExactLine $scd3d11Ini "UpdateCheck=on" "UpdateCheck=off" (Join-Path $scd3d11Folder "SCD3D11.ini")
	$files.Add((New-StagedFile "SCD3D11.dll" (Read-CheckedDll (Join-Path $scd3d11Folder "SCD3D11.dll") $scd3d11Sha256 "SCD3D11 0.5.0") "SCD3D11 0.5.0"))
	$files.Add((New-StagedFile "SCD3D11.ini" ([System.Text.Encoding]::Latin1.GetBytes($scd3d11Ini)) "as released, but UpdateCheck=off"))

	# Query UI Hooks 2.7.1 as released
	$files.Add((New-StagedFile "SC4QueryUIHooks.dll" (Read-CheckedDll (Join-Path $queryUIHooksFolder "SC4QueryUIHooks.dll") $queryUIHooksSha256 "Query UI Hooks 2.7.1") "Query UI Hooks 2.7.1"))
	foreach ($fileName in @("SC4QueryUIHooks.dat", "SC4QueryUIHooks.ini")) {
		$files.Add((New-StagedFile $fileName (Read-SourceFile (Join-Path $queryUIHooksFolder $fileName)) "as released"))
	}

	# Render Services 0.9.2: the DLL from the user's main install, and its ini from the 0.9.2
	# text in CRLF, as the installer writes it, with the demo panel on, so there is a panel to
	# see the scale on, and the update check off
	$renderServicesIni = [System.Text.Encoding]::Latin1.GetString((Read-SourceFile $renderServicesIniSource))
	$renderServicesIni = [regex]::Replace($renderServicesIni, "(?<!\r)\n", "`r`n")
	$renderServicesIni = Set-ExactLine $renderServicesIni "ShowDemoPanel=false" "ShowDemoPanel=true" $renderServicesIniSource
	$renderServicesIni = Set-ExactLine $renderServicesIni "CheckForUpdates=true" "CheckForUpdates=false" $renderServicesIniSource
	$files.Add((New-StagedFile "SC4RenderServices.dll" (Read-CheckedDll $RenderServicesDll $renderServicesSha256 "Render Services 0.9.2") "Render Services 0.9.2, from $(Split-Path $RenderServicesDll -Parent)"))
	$files.Add((New-StagedFile "SC4RenderServices.ini" ([System.Text.Encoding]::Latin1.GetBytes($renderServicesIni)) "the 0.9.2 text in CRLF, but ShowDemoPanel=true and CheckForUpdates=false"))

	foreach ($file in @(Read-DoeFiles $build)) {
		$files.Add($file)
	}

	return $files
}

# Which Department of Efficiency build a DLL is, told by its hash: the build's name, which is
# also its key in $doeSha256, "none" without a DLL, or the hash of a DLL neither build has
function Get-DoeBuildName([string]$path) {
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		return "none"
	}

	$sha256 = Get-Sha256Text (Read-SharedBytes $path)
	foreach ($build in $doeSha256.Keys) {
		if ($doeSha256[$build] -eq $sha256) {
			return $build
		}
	}

	return "an unknown build, SHA-256 $sha256"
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

# A text file's lines, decoded as UTF-8 without its byte order mark. The split leaves an empty
# last piece after a final newline, which is no line. Callers wrap the call in @().
function Get-TextLines([byte[]]$bytes) {
	$text = [System.Text.Encoding]::UTF8.GetString($bytes).TrimStart([char]0xFEFF)
	$lines = $text -split "`r?`n"
	if ($text.EndsWith("`n")) {
		$lines = $lines[0..($lines.Count - 2)]
	}

	return $lines
}

# Every line of an ini that sets a key in a section, as "Key=Value (line N)". Sections and keys
# are matched ignoring case and the spaces around them; a comment never matches, as its key
# part starts with ';'. Callers wrap the call in @().
function Find-IniKeyLines([string[]]$lines, [string]$section, [string]$key) {
	$found = [System.Collections.Generic.List[string]]::new()
	$currentSection = ""
	for ($index = 0; $index -lt $lines.Count; $index += 1) {
		$line = $lines[$index].Trim()
		if ($line.StartsWith("[") -and $line.EndsWith("]")) {
			$currentSection = $line.Substring(1, $line.Length - 2).Trim()
			continue
		}

		$equalsIndex = $line.IndexOf("=")
		if ($currentSection -ne $section -or $equalsIndex -lt 0) {
			continue
		}

		if ($line.Substring(0, $equalsIndex).Trim() -eq $key) {
			$found.Add("$line (line $($index + 1))")
		}
	}

	return $found.ToArray()
}

# Prints a text file with its size and line endings, each line indented, or that there is none
function Show-TextFile([string]$title, [string]$path) {
	Write-Host ""
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		Write-Host "== ${title}: none"
		return
	}

	$bytes = Read-SharedBytes $path
	$hasMark = $bytes.Length -ge 3 -and $bytes[0] -eq 0xEF -and $bytes[1] -eq 0xBB -and $bytes[2] -eq 0xBF
	$markNote = if ($hasMark) { ", byte order mark" } else { "" }
	Write-Host "== $title ($($bytes.Length) bytes, $(Get-LineEndingName ([System.Text.Encoding]::UTF8.GetString($bytes)))$markNote)"
	foreach ($line in @(Get-TextLines $bytes)) {
		Write-Host "  $line"
	}
}

# Prints one line on a file: its size, line endings and SHA-256, or that it is not there
function Show-FileSummary([string]$title, [string]$path) {
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		Write-Host "  ${title}: not there"
		return
	}

	$bytes = Read-SharedBytes $path
	Write-Host "  ${title}: $($bytes.Length) bytes, $(Get-LineEndingName ([System.Text.Encoding]::UTF8.GetString($bytes))), SHA-256 $(Get-Sha256Text $bytes)"
}

# Prints the lines that set the keys a check looks at in one section of an ini
function Show-KeyLines([string]$title, [string]$path, [string]$section, [string[]]$keys) {
	if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
		Write-Host "  ${title}: not there"
		return
	}

	$lines = @(Get-TextLines (Read-SharedBytes $path))
	foreach ($key in $keys) {
		$found = @(Find-IniKeyLines $lines $section $key)
		if ($found.Count -eq 0) {
			Write-Host "  $title [$section] ${key}: not set"
			continue
		}

		foreach ($line in $found) {
			Write-Host "  $title [$section] $line"
		}
	}
}

# A count with its noun, as "1 changed file" or "3 changed files"
function Get-CountText([int]$count, [string]$noun) {
	if ($count -eq 1) {
		return "1 $noun"
	}

	return "$count ${noun}s"
}

# One thing Restore puts right: the area it belongs to, for the summary; what it found there,
# one of the keys of $stepKindNouns or AddedWhole for a folder the stage did not find; the
# live path; and the path the backup and the after folder keep it under, relative to theirs
function New-RestoreStep([string]$area, [string]$kind, [string]$path, [string]$recordPath) {
	return [pscustomobject]@{ Area = $area; Kind = $kind; Path = $path; RecordPath = $recordPath }
}

# Adds the step that makes one file as the stage found it, when it needs one: copied back when
# changed or gone, removed when the stage found none
function Add-FileStep($steps, [string]$area, [string]$path, [string]$recordPath, [bool]$existed, [string]$backupFolder) {
	$isThere = Test-Path -LiteralPath $path -PathType Leaf
	if ($existed -and -not $isThere) {
		$steps.Add((New-RestoreStep $area "Missing" $path $recordPath))
		return
	}

	if ($existed -and -not (Test-SameFile (Join-Path $backupFolder $recordPath) $path)) {
		$steps.Add((New-RestoreStep $area "Changed" $path $recordPath))
		return
	}

	if (-not $existed -and $isThere) {
		$steps.Add((New-RestoreStep $area "Added" $path $recordPath))
	}
}

# Adds the steps that make one of the whole folders exactly as the stage found it. One the
# stage did not find is removed whole. Otherwise folders gone come back first, parents before
# their children, so even an empty one is there again; then files added since go and files
# changed or gone come back; then folders made since go, deepest first, so each is empty by
# the time it is removed.
function Add-FolderSteps($steps, [string]$area, [string]$folder, $record, [string]$backupFolder) {
	if (-not $record.existed) {
		if (Test-Path -LiteralPath $folder -PathType Container) {
			$steps.Add((New-RestoreStep $area "AddedWhole" $folder $area))
		}

		return
	}

	$filesBefore = @($record.files)
	$foldersBefore = @($record.folders)
	$liveFolders = @(Get-RelativeFolderPaths $folder)

	if (-not (Test-Path -LiteralPath $folder -PathType Container)) {
		$steps.Add((New-RestoreStep $area "MissingFolder" $folder $area))
	}

	# A parent's path is always shorter than its children's, so sorting by length orders them
	foreach ($relativePath in @($foldersBefore | Where-Object { $liveFolders -notcontains $_ } | Sort-Object Length)) {
		$steps.Add((New-RestoreStep $area "MissingFolder" (Join-Path $folder $relativePath) "$area\$relativePath"))
	}

	foreach ($relativePath in @(Get-RelativeFilePaths $folder)) {
		if ($filesBefore -notcontains $relativePath) {
			$steps.Add((New-RestoreStep $area "Added" (Join-Path $folder $relativePath) "$area\$relativePath"))
		}
	}

	foreach ($relativePath in $filesBefore) {
		Add-FileStep $steps $area (Join-Path $folder $relativePath) "$area\$relativePath" $true $backupFolder
	}

	foreach ($relativePath in @($liveFolders | Where-Object { $foldersBefore -notcontains $_ } | Sort-Object Length -Descending)) {
		$steps.Add((New-RestoreStep $area "AddedFolder" (Join-Path $folder $relativePath) "$area\$relativePath"))
	}
}

# Restore's summary line for one area: what the runs changed there, or that they changed nothing
function Get-AreaSummary([string]$area, $steps) {
	$areaSteps = @($steps | Where-Object { $_.Area -eq $area })
	if ($areaSteps.Count -eq 0) {
		return "${area}: unchanged"
	}

	# A folder the stage did not find has this one step, which says it all
	$wholeStep = $areaSteps | Where-Object { $_.Kind -eq "AddedWhole" } | Select-Object -First 1
	if ($wholeStep) {
		return "${area}: not there at the stage, removed whole with its $(Get-CountText (@(Get-RelativeFilePaths $wholeStep.Path).Count) "file")"
	}

	$parts = foreach ($kind in $stepKindNouns.Keys) {
		$count = @($areaSteps | Where-Object { $_.Kind -eq $kind }).Count
		if ($count -gt 0) {
			Get-CountText $count $stepKindNouns[$kind]
		}
	}

	return "${area}: " + ($parts -join ", ")
}

# Backs up what the runs may change, writes the manifest, then copies the mods into Plugins
function Invoke-Stage {
	$problem = Get-UserFolderProblem $userDirectory
	if ($problem) {
		throw $problem
	}

	if (-not (Test-Path -LiteralPath $pluginsFolder -PathType Container)) {
		throw "Not found: $pluginsFolder"
	}

	# One stage at a time, so no later backup takes an earlier stage's mods for the player's
	# own files
	$openManifest = Find-OpenManifest
	if ($openManifest) {
		throw "An earlier stage is not restored yet ($openManifest). Run -Restore first."
	}

	# A mod already in the test Plugins is someone's own copy or an earlier stage's; one in the
	# game's own Plugins is tested there, as a second copy here would load it from both folders,
	# the case step 5 tests on purpose
	foreach ($name in $modNames) {
		if (Test-Path -LiteralPath (Join-Path $pluginsFolder "$name.dll")) {
			throw "$name.dll is in $pluginsFolder already. Remove it, or run -Restore for the stage that put it there."
		}

		if (Test-Path -LiteralPath (Join-Path $GamePluginsDir "$name.dll")) {
			throw "$name.dll is in the game's own Plugins folder, $GamePluginsDir. A mod there is tested where it is, never copied into the test Plugins as well."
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

	if ($WithGameAutoSave -and -not (Test-Path -LiteralPath $gameAutoSaveIniPath -PathType Leaf)) {
		throw "No $autoSaveIniName in $GamePluginsDir to back up."
	}

	# Read and check every file to stage first, so a missing or wrong source stops the stage
	# before anything is written
	$stagedFiles = @(Read-StagedFiles $DoeBuild)

	$backupFolder = Join-Path $BackupRoot (Get-Date -Format "yyyyMMdd-HHmmss")
	if (Test-Path -LiteralPath $backupFolder) {
		throw "$backupFolder exists already. Try again in a second."
	}

	# Back up every file with a mod's name that is in Plugins already
	$pluginFiles = @()
	foreach ($fileName in $trackedFileNames) {
		$path = Join-Path $pluginsFolder $fileName
		$doesExist = Test-Path -LiteralPath $path -PathType Leaf
		if ($doesExist) {
			Copy-TestFile $path (Join-Path $backupFolder "$pluginsFolderName\$fileName")
		}

		$pluginFiles += [ordered]@{ name = $fileName; existedBefore = $doesExist }
	}

	# Back up the whole folders, noting what was in them, so Restore removes only what the runs
	# made there
	$folderRecords = [ordered]@{}
	foreach ($name in $wholeFolderNames) {
		$path = Join-Path $userDirectory $name
		$doesExist = Test-Path -LiteralPath $path -PathType Container
		$folderRecords[$name] = [ordered]@{
			path = $path
			existed = $doesExist
			files = @(Get-RelativeFilePaths $path)
			folders = @(Get-RelativeFolderPaths $path)
		}

		if ($doesExist) {
			Copy-TestFolder $path (Join-Path $backupFolder $name)
		}
	}

	$userFileRecords = [ordered]@{}
	foreach ($name in $userFileNames) {
		$path = Join-Path $userDirectory $name
		$doesExist = Test-Path -LiteralPath $path -PathType Leaf
		if ($doesExist) {
			Copy-TestFile $path (Join-Path $backupFolder $name)
		}

		$userFileRecords[$name] = [ordered]@{ path = $path; existed = $doesExist }
	}

	# Render Services empties its log at every start, so the one from before the test would be
	# lost; it also makes the folder when there is none
	$doesDocumentsLogExist = Test-Path -LiteralPath $DocumentsLogPath -PathType Leaf
	if ($doesDocumentsLogExist) {
		Copy-TestFile $DocumentsLogPath (Join-Path $backupFolder "$documentsRecordFolderName\$documentsLogName")
	}

	# The game's SC4AutoSave.ini, only read here, with the hash Restore confirms after copying
	# it back
	$gameAutoSaveRecord = $null
	if ($WithGameAutoSave) {
		$gameAutoSaveRecord = [ordered]@{ path = $gameAutoSaveIniPath; sha256 = (Get-FileHash -LiteralPath $gameAutoSaveIniPath).Hash }
		Copy-TestFile $gameAutoSaveIniPath (Join-Path $backupFolder "$gameRecordFolderName\$autoSaveIniName")
	}

	$manifestData = [ordered]@{
		format = 1
		stagedAt = (Get-Date).ToString("s")
		restoredAt = $null
		userDir = $userDirectory
		pluginsFolder = $pluginsFolder
		doeBuild = $DoeBuild
		doeSwaps = @()
		pluginFiles = $pluginFiles
		folders = $folderRecords
		userFiles = $userFileRecords
		documentsLog = [ordered]@{
			path = $DocumentsLogPath
			existed = $doesDocumentsLogExist
			folderExisted = (Test-Path -LiteralPath (Split-Path $DocumentsLogPath -Parent) -PathType Container)
		}
		withGameAutoSave = $WithGameAutoSave.IsPresent
		gameAutoSaveIni = $gameAutoSaveRecord
	}

	# Check the manifest as Restore will, before anything outside the backup changes: a stage
	# Restore would refuse is no stage to test with. Under -WhatIf there is no backup to check.
	if (-not $WhatIfPreference) {
		$problem = Get-ManifestProblem ($manifestData | ConvertTo-Json -Depth 8 | ConvertFrom-Json) $backupFolder
		if ($problem) {
			throw "The stage's own backup in $backupFolder fails Restore's check: $problem Nothing outside it was changed."
		}
	}

	# Write the manifest before anything changes, so Restore can undo a stage cut short
	Write-Manifest $manifestData (Join-Path $backupFolder "manifest.json") "Write the manifest"

	foreach ($file in $stagedFiles) {
		Write-TestBytes (Join-Path $pluginsFolder $file.Name) $file.Bytes
	}

	# Summary
	$backedUpPluginCount = @($pluginFiles | Where-Object { $_.existedBefore }).Count
	$stagedHeading = if ($WhatIfPreference) { "Nothing was changed (-WhatIf). Stage would copy into ${pluginsFolder}:" } else { "Staged in ${pluginsFolder}:" }
	Write-Host $stagedHeading
	foreach ($file in $stagedFiles) {
		Write-Host "  $($file.Name) ($($file.Bytes.Length) bytes): $($file.Note)"
	}

	$backupHeading = if ($WhatIfPreference) { "It would back up first, into ${backupFolder}:" } else { "Backed up first, into ${backupFolder}:" }
	Write-Host $backupHeading
	Write-Host "  Plugins: $(Get-CountText $backedUpPluginCount "file") with a test mod's name"
	foreach ($name in $wholeFolderNames) {
		$record = $folderRecords[$name]
		$folderText = if ($record.existed) { "$(Get-CountText $record.files.Count "file") in $(Get-CountText ($record.folders.Count + 1) "folder")" } else { "not there, so Restore removes it whole" }
		Write-Host "  ${name}: $folderText"
	}

	foreach ($name in $userFileNames) {
		$fileText = if ($userFileRecords[$name].existed) { "found" } else { "not there, so Restore removes it" }
		Write-Host "  ${name}: $fileText"
	}

	$documentsText = if ($doesDocumentsLogExist) { "found" } else { "not there, so Restore removes it" }
	Write-Host "  ${DocumentsLogPath}: $documentsText"
	if ($WithGameAutoSave) {
		Write-Host "  ${gameAutoSaveIniPath}: found, SHA-256 $($gameAutoSaveRecord.sha256)"
	}

	if ($WhatIfPreference) {
		return
	}

	Write-Host "Collect each run with -Collect -Label <name>, and put everything back with -Restore after the last run."
}

# Copies what a run left into the open stage's runs\<label>\, reading only outside it
function Invoke-Collect {
	# The label names a folder: no separators or other characters Windows refuses there, and
	# no dots or spaces at the end, which Windows drops (so "." and ".." too)
	if (-not $Label -or $Label.IndexOfAny([System.IO.Path]::GetInvalidFileNameChars()) -ge 0 -or $Label.TrimEnd(". ") -ne $Label) {
		throw "Give -Collect a -Label that can name a folder, such as vsync-off."
	}

	$openStage = Read-OpenStage
	$runFolder = Join-Path $openStage.BackupFolder "runs\$Label"
	if (Test-Path -LiteralPath $runFolder) {
		throw "$runFolder exists already. Give this run another -Label."
	}

	$userFolder = $openStage.UserFolder
	$plugins = Join-Path $userFolder $pluginsFolderName
	$state = Join-Path $userFolder $stateFolderName
	$logs = Join-Path $userFolder $logsFolderName

	# What to copy, as the file and its place in the run's folder
	$copies = [System.Collections.Generic.List[object]]::new()
	foreach ($relativePath in @(Get-RelativeFilePaths $logs)) {
		$copies.Add(@{ Source = (Join-Path $logs $relativePath); Target = "$logsFolderName\$relativePath" })
	}

	$copies.Add(@{ Source = (Join-Path $plugins "SC4QueryUIHooks.log"); Target = "$pluginsFolderName\SC4QueryUIHooks.log" })
	$copies.Add(@{ Source = (Join-Path $GamePluginsDir $autoSaveLogName); Target = "$gameRecordFolderName\$autoSaveLogName" })
	$copies.Add(@{ Source = $DocumentsLogPath; Target = "$documentsRecordFolderName\$documentsLogName" })
	foreach ($name in $modNames) {
		$copies.Add(@{ Source = (Join-Path $plugins "$name.ini"); Target = "$pluginsFolderName\$name.ini" })
	}

	$copies.Add(@{ Source = $gameAutoSaveIniPath; Target = "$gameRecordFolderName\$autoSaveIniName" })
	foreach ($fileName in $sessionFileNames) {
		$copies.Add(@{ Source = (Join-Path $state $fileName); Target = "$stateFolderName\$fileName" })
	}

	$heading = if ($WhatIfPreference) { "Nothing was changed (-WhatIf). Collect would copy into ${runFolder}:" } else { "Copied into ${runFolder}:" }
	Write-Host $heading
	if (-not (Test-Path -LiteralPath $logs -PathType Container)) {
		Write-Host "  ${logsFolderName}: not there"
	}

	# A file the game holds without letting others read it is reported and skipped, so one
	# locked log does not cost the rest
	foreach ($copy in $copies) {
		if (-not (Test-Path -LiteralPath $copy.Source -PathType Leaf)) {
			Write-Host "  $($copy.Target): not there"
			continue
		}

		try {
			Copy-SharedFile $copy.Source (Join-Path $runFolder $copy.Target)
			Write-Host "  $($copy.Target) ($((Get-Item -LiteralPath $copy.Source -Force).Length) bytes)"
		}
		catch {
			Write-Host "  $($copy.Target): could not be copied, $($_.Exception.Message)"
		}
	}
}

# Prints what a tester looks at between runs, reading only
function Invoke-Show {
	if (Test-GameRunning) {
		Write-Host "SimCity 4 is running, so these files may change while they are read."
		Write-Host ""
	}

	Write-Host "Test mods' files in ${pluginsFolder}:"
	$presentCount = 0
	foreach ($fileName in $trackedFileNames) {
		$path = Join-Path $pluginsFolder $fileName
		if (Test-Path -LiteralPath $path -PathType Leaf) {
			$item = Get-Item -LiteralPath $path -Force
			Write-Host ("  {0} ({1} bytes, {2:yyyy-MM-dd HH:mm:ss})" -f $item.Name, $item.Length, $item.LastWriteTime)
			$presentCount += 1
		}
	}

	if ($presentCount -eq 0) {
		Write-Host "  none"
	}

	Write-Host ""
	Write-Host "Department of Efficiency build in Plugins: $(Get-DoeBuildName (Join-Path $pluginsFolder "DepartmentEfficiency.dll"))"

	# The four mods' inis always, the other inis with a mod's name only when a run made them
	Write-Host ""
	Write-Host "Inis:"
	foreach ($name in $modNames) {
		Show-FileSummary "$pluginsFolderName\$name.ini" (Join-Path $pluginsFolder "$name.ini")
	}

	foreach ($fileName in $trackedFileNames) {
		$path = Join-Path $pluginsFolder $fileName
		$isMainIni = $modNames -contains [System.IO.Path]::GetFileNameWithoutExtension($fileName)
		if ($fileName.EndsWith(".ini") -and -not $isMainIni -and (Test-Path -LiteralPath $path -PathType Leaf)) {
			Show-FileSummary "$pluginsFolderName\$fileName" $path
		}
	}

	Show-FileSummary $preferencesFileName (Join-Path $userDirectory $preferencesFileName)
	Show-FileSummary "Game Plugins\$autoSaveIniName" $gameAutoSaveIniPath

	Write-Host ""
	Write-Host "Key lines:"
	foreach ($check in $keyLineChecks) {
		Show-KeyLines $check.Title $check.Path $check.Section $check.KeyNames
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

	$openManifest = Find-OpenManifest
	if ($openManifest) {
		$data = Read-Manifest $openManifest
		Write-Host ""
		Write-Host "Staged, not restored yet: $openManifest"
		Write-Host "  Department of Efficiency build per the manifest: $($data.doeBuild), $(Get-CountText (@($data.doeSwaps).Count) "swap") since the stage"
	}
}

# Puts the other Department of Efficiency build in Plugins between runs of an open stage
function Invoke-SwapDoe {
	$openStage = Read-OpenStage
	$plugins = Join-Path $openStage.UserFolder $pluginsFolderName

	# The name of a known build is its key, so it compares with -SwapDoe as it is
	$currentBuild = Get-DoeBuildName (Join-Path $plugins "DepartmentEfficiency.dll")
	if ($currentBuild -eq $SwapDoe) {
		throw "The $SwapDoe build is staged already. Nothing was changed."
	}

	# Read and check the build first, so a wrong DLL changes nothing
	$doeFiles = @(Read-DoeFiles $SwapDoe)

	# Keep the ini the runs left, as the swap replaces it with the build's own and Restore's
	# after folder only sees the last one
	$liveIni = Join-Path $plugins "DepartmentEfficiency.ini"
	if (Test-Path -LiteralPath $liveIni -PathType Leaf) {
		Copy-TestFile $liveIni (Join-Path $openStage.BackupFolder "swaps\$(Get-Date -Format "yyyyMMdd-HHmmss")-to-$SwapDoe\DepartmentEfficiency.ini")
	}

	foreach ($file in $doeFiles) {
		Write-TestBytes (Join-Path $plugins $file.Name) $file.Bytes
	}

	# Record the swap. Restore does not use it: it puts back what the stage found either way.
	$data = $openStage.Data
	$data.doeBuild = $SwapDoe
	$data.doeSwaps = @($data.doeSwaps) + [ordered]@{ at = (Get-Date).ToString("s"); from = $currentBuild; to = $SwapDoe }
	Write-Manifest $data $openStage.ManifestPath "Record the swap to the $SwapDoe build"

	if ($WhatIfPreference) {
		Write-Host "Nothing was changed (-WhatIf)."
		return
	}

	Write-Host "Department of Efficiency in $plugins is now the $SwapDoe build (it was $currentBuild)."
}

# Keeps what the runs left, then puts everything the stage backed up back as it was
function Invoke-Restore {
	$openStage = Read-OpenStage
	$data = $openStage.Data
	$backupFolder = $openStage.BackupFolder
	$userFolder = $openStage.UserFolder
	$plugins = Join-Path $userFolder $pluginsFolderName
	$documentsFolder = Split-Path $DocumentsLogPath -Parent

	# Find what the runs changed, area by area, before anything is copied or changed
	$steps = [System.Collections.Generic.List[object]]::new()
	foreach ($entry in $data.pluginFiles) {
		Add-FileStep $steps $pluginsFolderName (Join-Path $plugins $entry.name) "$pluginsFolderName\$($entry.name)" $entry.existedBefore $backupFolder
	}

	foreach ($name in $wholeFolderNames) {
		Add-FolderSteps $steps $name (Join-Path $userFolder $name) $data.folders.$name $backupFolder
	}

	foreach ($name in $userFileNames) {
		Add-FileStep $steps $name (Join-Path $userFolder $name) $name $data.userFiles.$name.existed $backupFolder
	}

	# Render Services makes its Documents folder when there is none; it goes too, once empty
	Add-FileStep $steps $documentsRecordFolderName $DocumentsLogPath "$documentsRecordFolderName\$documentsLogName" $data.documentsLog.existed $backupFolder
	if (-not $data.documentsLog.folderExisted -and (Test-Path -LiteralPath $documentsFolder -PathType Container)) {
		$steps.Add((New-RestoreStep $documentsRecordFolderName "AddedFolder" $documentsFolder $documentsRecordFolderName))
	}

	if ($data.withGameAutoSave) {
		Add-FileStep $steps $gameRecordFolderName $gameAutoSaveIniPath "$gameRecordFolderName\$autoSaveIniName" $true $backupFolder
	}

	# The summary is made now, while a folder about to be removed whole can still be counted
	$areas = @($pluginsFolderName) + $wholeFolderNames + $userFileNames + @($documentsRecordFolderName)
	if ($data.withGameAutoSave) {
		$areas += $gameRecordFolderName
	}

	$summaryLines = @(foreach ($area in $areas) { Get-AreaSummary $area $steps })

	# Keep every file the runs added or changed, for the record, before anything is put back:
	# in after\, or in after-<time>\ when an earlier Restore stopped part way and made one
	$afterFolder = Join-Path $backupFolder "after"
	if (Test-Path -LiteralPath $afterFolder) {
		$afterFolder = Join-Path $backupFolder "after-$(Get-Date -Format "yyyyMMdd-HHmmss")"
	}

	foreach ($step in $steps) {
		$afterPath = Join-Path $afterFolder $step.RecordPath
		switch ($step.Kind) {
			"Changed" { Copy-TestFile $step.Path $afterPath }
			"Added" { Copy-TestFile $step.Path $afterPath }
			"AddedWhole" { Copy-TestFolder $step.Path $afterPath }
		}
	}

	# Put everything back, in the order the steps were found in
	foreach ($step in $steps) {
		$backupPath = Join-Path $backupFolder $step.RecordPath
		switch ($step.Kind) {
			"MissingFolder" { New-TestFolder $step.Path }
			"Changed" { Copy-TestFile $backupPath $step.Path }
			"Missing" { Copy-TestFile $backupPath $step.Path }
			"Added" { Remove-TestItem $step.Path }
			"AddedFolder" { Remove-EmptyTestFolder $step.Path }
			"AddedWhole" { Remove-TestItem $step.Path }
		}
	}

	# Confirm the game's SC4AutoSave.ini is the file the stage found, byte for byte, as it is
	# the one file in the game's folder this script writes. A mismatch leaves the stage open,
	# so Restore can run again.
	if ($data.withGameAutoSave -and -not $WhatIfPreference) {
		$sha256 = (Get-FileHash -LiteralPath $gameAutoSaveIniPath).Hash
		if ($sha256 -ne $data.gameAutoSaveIni.sha256) {
			throw "$gameAutoSaveIniPath has SHA-256 $sha256 after Restore, not $($data.gameAutoSaveIni.sha256) as at the stage. The stage stays open; its backup is in $backupFolder\$gameRecordFolderName."
		}

		$summaryLines += "$gameAutoSaveIniPath has SHA-256 $sha256 again, as at the stage"
	}

	# Mark the stage restored, so the next -Stage may run
	$data.restoredAt = (Get-Date).ToString("s")
	Write-Manifest $data $openStage.ManifestPath "Mark the stage restored"

	$heading = if ($WhatIfPreference) { "Nothing was changed (-WhatIf). Restore would find and put back:" } else { "Put back as the stage in $backupFolder found them:" }
	Write-Host $heading
	foreach ($line in $summaryLines) {
		Write-Host "  $line"
	}

	if ($WhatIfPreference) {
		return
	}

	$afterText = if (Test-Path -LiteralPath $afterFolder) { $afterFolder } else { "nothing, as the runs added and changed nothing" }
	Write-Host "What the runs left: $afterText"
}

#// Entry Point

$actionCount = [int]$Stage.IsPresent + [int]$Collect.IsPresent + [int]$Show.IsPresent + [int]$Restore.IsPresent + [int]($SwapDoe -ne "")
if ($actionCount -ne 1) {
	throw "Give one of -Stage, -Collect, -Show, -SwapDoe or -Restore."
}

# Render Services' log is the one file outside the user folder Restore may replace or remove
# besides SC4AutoSave.ini, so the parameter may name that log and nothing else
if (-not [System.IO.Path]::IsPathFullyQualified($DocumentsLogPath) -or [System.IO.Path]::GetFileName($DocumentsLogPath) -ne $documentsLogName) {
	throw "-DocumentsLogPath must be the full path of a file named $documentsLogName."
}

# Refuse to change anything beside the game
#
# It holds the DLLs it loaded, may write the inis, the queue and the cities at any moment, and
# its loader may run whenever a file name changes in Plugins.
if (($Stage -or $SwapDoe -or $Restore) -and (Test-GameRunning)) {
	throw "SimCity 4 is running. Quit it first."
}

if ($Stage) {
	Invoke-Stage
}
elseif ($Collect) {
	Invoke-Collect
}
elseif ($SwapDoe) {
	Invoke-SwapDoe
}
elseif ($Restore) {
	Invoke-Restore
}
else {
	Invoke-Show
}
