# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
param([string]$QtRoot = $env:QTDIR, [string]$DependenciesDirectory = '', [int]$Jobs = 4)
$ErrorActionPreference = 'Stop'
if (!$QtRoot) { throw 'Set QTDIR or pass -QtRoot.' }
if (!$DependenciesDirectory) { $DependenciesDirectory = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) ((Split-Path -Leaf (Split-Path -Parent $PSScriptRoot)) + '-build/dependencies') }
$sourceDirectory = Join-Path $DependenciesDirectory 'qtsvg-source'
$buildDirectory = Join-Path $DependenciesDirectory 'qtsvg-build'
$installDirectory = Join-Path $DependenciesDirectory 'qtsvg'
# This fallback is pinned to the Qt 6.12.0 SDK used for Windows validation.
# Other SDK versions should install their matching QtSvg module through Qt.
if (!(Test-Path -LiteralPath $sourceDirectory)) {
    & git clone https://code.qt.io/qt/qtsvg.git $sourceDirectory
    if ($LASTEXITCODE) { throw 'Cannot clone QtSvg.' }
}
& git -C $sourceDirectory checkout --detach 883a58532078d003cefef0a549bfe9f885ce41f5
if ($LASTEXITCODE) { throw 'Cannot select the pinned QtSvg revision.' }
& cmake -S $sourceDirectory -B $buildDirectory -G Ninja "-DCMAKE_PREFIX_PATH=$QtRoot" '-DCMAKE_BUILD_TYPE=Release' "-DCMAKE_INSTALL_PREFIX=$installDirectory" '-DBUILD_TESTING=OFF'
if ($LASTEXITCODE) { throw 'QtSvg configuration failed. Run from an MSVC developer shell.' }
& cmake --build $buildDirectory --parallel $Jobs
if ($LASTEXITCODE) { throw 'QtSvg build failed.' }
& cmake --install $buildDirectory
if ($LASTEXITCODE) { throw 'QtSvg install failed.' }
Write-Output $installDirectory
