<# :
@echo off
rem Builds the release zip:   tools\package.cmd SOURCE-URL     (URL: where this release's source is published)
rem Needs only Windows: cmd runs these lines, PowerShell (part of Windows) runs the rest of this file.
if "%~1"=="" (echo usage: package.cmd SOURCE-URL 1>&2 & exit /b 1)
setlocal
set "PKG_URL=%~1"
set "PKG_ROOT=%~dp0.."
powershell -NoProfile -ExecutionPolicy Bypass -Command "& ([scriptblock]::Create([IO.File]::ReadAllText('%~f0')))"
exit /b %errorlevel%
#>

# dist\kp-refgl-<version>.zip holds ref_gl.dll, ref_gl.pdb (its symbols: crash reports name functions and lines when it
# sits beside the DLL), README.md, LICENSE, CREDITS.md, the manual\ folder and SOURCE.txt, which names where the complete
# corresponding source code is published (GNU GPL v2, section 3). The version comes from ref_gl\ref_version.h.
#
# It stops if a file is missing, the working tree differs from its commit, the DLL was built from another commit or with
# uncommitted changes (build\ref_gl\gen\ref_build.h), or ref_gl.pdb does not belong to the DLL. A release is then
# reproducible: the same commit built with the same compiler gives the same DLL and a matching PDB.

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path $env:PKG_ROOT).Path
$url = $env:PKG_URL.Trim()
$dll = Join-Path $root 'build\ref_gl\ref_gl.dll'
$pdb = Join-Path $root 'build\ref_gl\ref_gl.pdb'
$out = Join-Path $root 'dist'

function Stop-Package ($message) {
	[Console]::Error.WriteLine("package: $message")
	exit 1
}

if (-not $url) { Stop-Package 'the source URL is empty' }

# the version
$ver = 'dev'
$header = Join-Path $root 'ref_version.h'
if ((Test-Path $header) -and ([IO.File]::ReadAllText($header) -match '#define\s+REF_VERSION_STRING\s+"([^"]+)"')) {
	$ver = $Matches[1]
}

# the files: source path, name in the zip
$files = New-Object System.Collections.ArrayList
[void]$files.Add(@($dll, 'ref_gl.dll'))
[void]$files.Add(@($pdb, 'ref_gl.pdb'))
foreach ($doc in 'README.md', 'LICENSE', 'CREDITS.md') { [void]$files.Add(@((Join-Path $root $doc), $doc)) }
$manual = Join-Path $root 'manual'
if (Test-Path $manual) {
	foreach ($md in Get-ChildItem $manual -Filter '*.md' | Sort-Object Name) { [void]$files.Add(@($md.FullName, "manual/$($md.Name)")) }
}
$missing = @($files | Where-Object { -not (Test-Path $_[0]) } | ForEach-Object { $_[0] })
if ($missing.Count) { Stop-Package ("missing " + ($missing -join ', ')) }

# GUID of the PDB the DLL names (its CodeView debug record)
function Get-DllPdbGuid ($path) {
	$b = [IO.File]::ReadAllBytes($path)
	$pe = [BitConverter]::ToInt32($b, 0x3C)
	$nsec = [BitConverter]::ToUInt16($b, $pe + 6)
	$optsize = [BitConverter]::ToUInt16($b, $pe + 20)
	$opt = $pe + 24
	$dbgRva = [BitConverter]::ToUInt32($b, $opt + 96 + 6 * 8)
	$dbgSize = [BitConverter]::ToUInt32($b, $opt + 96 + 6 * 8 + 4)
	$at = $null
	for ($i = 0; $i -lt $nsec; $i++) {
		$s = $opt + $optsize + $i * 40
		$vsize = [BitConverter]::ToUInt32($b, $s + 8); $va = [BitConverter]::ToUInt32($b, $s + 12)
		$rawsize = [BitConverter]::ToUInt32($b, $s + 16); $rawptr = [BitConverter]::ToUInt32($b, $s + 20)
		if ($dbgRva -ge $va -and $dbgRva -lt $va + [Math]::Max($vsize, $rawsize)) { $at = $dbgRva - $va + $rawptr }
	}
	if ($null -eq $at) { return $null }
	for ($i = 0; $i -lt [int]($dbgSize / 28); $i++) {
		$e = $at + $i * 28
		$ptr = [BitConverter]::ToUInt32($b, $e + 24)
		if ([BitConverter]::ToUInt32($b, $e + 12) -eq 2 -and [Text.Encoding]::ASCII.GetString($b, $ptr, 4) -eq 'RSDS') {
			return [BitConverter]::ToString($b, $ptr + 4, 16)
		}
	}
	return $null
}

# GUID of a PDB (MSF 7.0 file, stream 1: version, signature, age, GUID)
function Get-PdbGuid ($path) {
	$p = [IO.File]::ReadAllBytes($path)
	if ([Text.Encoding]::ASCII.GetString($p, 0, 24) -ne 'Microsoft C/C++ MSF 7.00') { return $null }
	$block = [BitConverter]::ToUInt32($p, 32)
	$dirbytes = [BitConverter]::ToUInt32($p, 44)
	$mapaddr = [BitConverter]::ToUInt32($p, 52)
	$ndir = [int][Math]::Ceiling($dirbytes / $block)
	$dir = New-Object byte[] ($ndir * $block)
	for ($i = 0; $i -lt $ndir; $i++) {
		$n = [BitConverter]::ToUInt32($p, $mapaddr * $block + 4 * $i)
		[Array]::Copy($p, [long]$n * $block, $dir, $i * $block, $block)
	}
	$nstreams = [BitConverter]::ToUInt32($dir, 0)
	$size0 = [BitConverter]::ToUInt32($dir, 4)
	if ($size0 -eq [uint32]::MaxValue) { $size0 = 0 }
	$first1 = 4 + 4 * $nstreams + 4 * [int][Math]::Ceiling($size0 / $block)	# stream 0's block list, then stream 1's
	$n = [BitConverter]::ToUInt32($dir, $first1)
	return [BitConverter]::ToString($p, [long]$n * $block + 12, 16)
}

# a release build: committed tree, DLL built from it, PDB of that DLL
$problems = New-Object System.Collections.ArrayList
if (& git -C $root status --porcelain --untracked-files=no) { [void]$problems.Add('the working tree has uncommitted changes') }
$head = (& git -C $root rev-parse --short=12 HEAD)
$build = Join-Path $root 'build\ref_gl\gen\ref_build.h'
if (-not (Test-Path $build)) {
	[void]$problems.Add('no build identity beside the DLL (build\ref_gl\gen\ref_build.h): rebuild with build.cmd')
} else {
	$id = [IO.File]::ReadAllText($build)
	$commit = if ($id -match 'REF_BUILD_COMMIT\s+"([^"]+)"') { $Matches[1] } else { '' }
	if ($commit -ne $head) { [void]$problems.Add("the DLL was built from $commit, the checkout is ${head}: rebuild") }
	if ($id -match 'REF_BUILD_DIRTY\s+1') { [void]$problems.Add('the DLL was built with uncommitted changes: commit, then rebuild') }
}
# the DLL itself must carry the checkout's commit (the header above is rewritten before compiling, so after a failed
# rebuild it names a commit the DLL was not built from): its version resource holds "<version>+<commit>"
$want = [Text.Encoding]::Unicode.GetBytes("$ver+$head`0")
$latin = [Text.Encoding]::GetEncoding(28591)
if (-not $latin.GetString([IO.File]::ReadAllBytes($dll)).Contains($latin.GetString($want))) {
	[void]$problems.Add("the DLL does not carry version $ver+$head (built from another commit, or with uncommitted changes): rebuild")
}
$guid = Get-DllPdbGuid $dll
if (-not $guid) { [void]$problems.Add('the DLL names no PDB') }
elseif ((Get-PdbGuid $pdb) -ne $guid) { [void]$problems.Add('ref_gl.pdb does not belong to the DLL') }
if ($problems.Count) { Stop-Package ("not a release build:`n  " + ($problems -join "`n  ")) }

# the zip
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
if (-not (Test-Path $out)) { [void](New-Item -ItemType Directory $out) }
$zpath = Join-Path $out "kp-refgl-$ver.zip"
if (Test-Path $zpath) { Remove-Item $zpath }
$source = "kp-refgl $ver`: a replacement ref_gl.dll for Kingpin: Life of Crime.`n" +
	"Licensed under the GNU General Public License, version 2 or later (see LICENSE).`n`n" +
	"The complete corresponding source code of this release is available at:`n$url`n"
$zip = [IO.Compression.ZipFile]::Open($zpath, 'Create')
try {
	foreach ($f in $files) { [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f[0], $f[1], 'Optimal') }
	$w = New-Object IO.StreamWriter ($zip.CreateEntry('SOURCE.txt').Open()), (New-Object Text.UTF8Encoding $false)
	$w.Write($source)
	$w.Close()
} finally {
	$zip.Dispose()
}
Write-Output "${zpath}: $($files.Count + 1) files"
