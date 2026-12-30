# Copyright (C) 2026 The Community Kingpin contributors
# GNU General Public License, version 2 or later (see LICENSE).
#
# Builds the Windows installer, community-kingpin.msi, from the x86 and x64 build trees (cmake --preset win32-release and
# win64, already built). Needs WiX 5 with its UI extension:
#   dotnet tool install --global wix --version 5.0.2
#   wix extension add -g WixToolset.UI.wixext/5.0.2
# Usage, from the repository root:
#   powershell -File installer\build-msi.ps1 [-X86 build\win32-release] [-X64 build\win64] [-Version 1.22.1]
#       [-Out dist\community-kingpin.msi] [-SourceUrl URL]
# -Version defaults to the numeric part of KP_RELEASE (qcommon/qcommon.h). Each build tree is staged with cmake --install,
# with its .pdb files, in a folder beside -Out; the installer itself is community-kingpin.wxs. When the x86 tree was built
# with libkpnp (KP_KPNP_DIR is set), SOURCE.txt names libkpnp and its tag, KPNP_REF in .github/workflows/build.yml.
param(
	[string]$X86 = 'build\win32-release',
	[string]$X64 = 'build\win64',
	[string]$Version = '',
	[string]$Out = 'dist\community-kingpin.msi',
	[string]$SourceUrl = 'https://github.com/kp-community/Kingpin'
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot

# a path given on the command line, relative to the current folder unless it is absolute
function Get-FullPath([string]$p) {
	if ([IO.Path]::IsPathRooted($p)) { return [IO.Path]::GetFullPath($p) }
	return [IO.Path]::GetFullPath((Join-Path (Get-Location) $p))
}

if (-not $Version) {
	$line = Select-String -Path (Join-Path $repo 'qcommon\qcommon.h') -Pattern '^#define\s+KP_RELEASE\s+"(\d+\.\d+\.\d+)'
	if (-not $line) { throw 'KP_RELEASE not found in qcommon\qcommon.h' }
	$Version = $line.Matches[0].Groups[1].Value
}
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "-Version must be major.minor.patch, not '$Version'" }

$Out = Get-FullPath $Out
$stage = Join-Path (Split-Path -Parent $Out) 'msi-stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }

# each build as cmake --install lays it out, with the symbols beside the programs
$trees = @{ x86 = $X86; x64 = $X64 }
foreach ($arch in $trees.Keys) {
	$tree = Get-FullPath $trees[$arch]
	& cmake --install $tree --prefix (Join-Path $stage $arch) | Out-Null
	if ($LASTEXITCODE) { throw "cmake --install $tree failed" }
	Get-ChildItem $tree -Filter '*_kpc*.pdb' | Copy-Item -Destination (Join-Path $stage $arch)
}

# the documents, as the release zips have them
$docs = Join-Path $stage 'docs'
New-Item -ItemType Directory -Force $docs | Out-Null
Copy-Item (Join-Path $repo 'README.md'), (Join-Path $repo 'LICENSE'), (Join-Path $repo 'CREDITS.md') $docs
Copy-Item (Join-Path $repo 'ref_gl\CREDITS.md') (Join-Path $docs 'ref_gl-CREDITS.md')
$commit = (& git -C $repo rev-parse HEAD).Trim()
$source = @(
	"Community Kingpin $Version is free software. Its source code is under the GNU General Public License, version 2 or later (LICENSE).",
	"The engine program includes WAMR, the WebAssembly Micro Runtime, under the Apache License 2.0 with the LLVM exception",
	"(WAMR-LICENSE.txt), so it is distributed under the GPL, version 3 (COPYING.GPL3). The renderer is distributed under version 2 or later.",
	"The complete corresponding source code: $SourceUrl, commit $commit. WAMR's source is part of it (thirdparty/wamr/)."
)
if (Select-String -Path (Join-Path (Get-FullPath $X86) 'CMakeCache.txt') -Pattern '^KP_KPNP_DIR:\w+=.' -Quiet) {
	$line = Select-String -Path (Join-Path $repo '.github\workflows\build.yml') -Pattern '^\s*KPNP_REF:\s*(\S+)'
	if (-not $line) { throw 'KPNP_REF not found in .github\workflows\build.yml' }
	$kpnpRef = $line.Matches[0].Groups[1].Value
	$source += "The engine program includes libkpnp $kpnpRef, the Kingpin Network Protocol library (GPL, version 2 or later):",
		"https://github.com/kp-community/kp-network-protocol/tree/$kpnpRef"
}
Set-Content -Path (Join-Path $docs 'SOURCE.txt') -Encoding ascii -Value $source

New-Item -ItemType Directory -Force (Split-Path -Parent $Out) | Out-Null
& wix build (Join-Path $PSScriptRoot 'community-kingpin.wxs') -arch x86 -ext WixToolset.UI.wixext -o $Out `
	-d "Version=$Version" -d "X86=$(Join-Path $stage 'x86')" -d "X64=$(Join-Path $stage 'x64')" -d "Docs=$docs" `
	-d "Icon=$(Join-Path $repo 'win32\kingpin.ico')" -d "SetupDll=$(Join-Path (Get-FullPath $X86) 'kpc_setup.dll')"
if ($LASTEXITCODE) { throw 'wix build failed' }
Remove-Item -Force ([IO.Path]::ChangeExtension($Out, '.wixpdb')) -ErrorAction SilentlyContinue
Write-Output "$Out ($Version)"
