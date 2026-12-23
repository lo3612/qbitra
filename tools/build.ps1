# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612
param(
    [string]$QtRoot = $env:QTDIR,
    [string]$BuildDirectory = '',
    [string]$SvgRoot = '',
    [string]$VersionSuffix = '',
    [string]$LreleaseExecutable = '',
    [string]$NinjaExecutable = '',
    [int]$Jobs = 4,
    [switch]$BuildTests,
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'
$projectDirectory = Split-Path -Parent $PSScriptRoot
if (!$BuildDirectory) { $BuildDirectory = Join-Path (Split-Path -Parent $projectDirectory) ((Split-Path -Leaf $projectDirectory) + '-build/out') }
if (!$QtRoot) { throw 'Set QTDIR or pass -QtRoot with a Qt 6.6+ desktop SDK.' }
$QtRoot = [IO.Path]::GetFullPath($QtRoot)
$BuildDirectory = [IO.Path]::GetFullPath($BuildDirectory)
if (!$SvgRoot) { $SvgRoot = $QtRoot }
$SvgRoot = [IO.Path]::GetFullPath($SvgRoot)
if (!$LreleaseExecutable) { $LreleaseExecutable = Join-Path $QtRoot 'bin/lrelease.exe' }
if (!$NinjaExecutable) { $NinjaExecutable = (Get-Command ninja -ErrorAction Stop).Source }
foreach ($file in @($LreleaseExecutable, $NinjaExecutable)) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing build tool: $file" }
}
if (!(Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $visualStudioDirectory = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$visualStudioDirectory) { throw 'Install Visual Studio C++ Build Tools with the Windows SDK.' }
    $vcvars = Join-Path $visualStudioDirectory 'VC/Auxiliary/Build/vcvars64.bat'
    $compilerEnvironment = & $env:COMSPEC /d /c "call `"$vcvars`" >nul && set"
    if ($LASTEXITCODE) { throw 'Cannot initialize the MSVC environment.' }
    foreach ($line in $compilerEnvironment) {
        if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process') }
    }
}
New-Item -ItemType Directory -Path $BuildDirectory -Force | Out-Null
# Detect the installed compiler's actual localized dependency prefix. CMake's
# default detection can misdecode the Chinese MSVC output on Windows.
$probeSource = Join-Path $BuildDirectory 'include-prefix-probe.cpp'
$probeObject = Join-Path $BuildDirectory 'include-prefix-probe.obj'
[IO.File]::WriteAllText($probeSource, '#include <stdio.h>')
$compilerOutput = & cl /nologo /showIncludes /c $probeSource "/Fo$probeObject" 2>&1
if ($LASTEXITCODE) { throw 'MSVC dependency-prefix probe failed.' }
$includePrefix = ''
foreach ($line in $compilerOutput) {
    if ("$line" -match '^(.*?)([A-Za-z]:[\\/].*[\\/]stdio\.h)$') { $includePrefix = $Matches[1]; break }
}
if (!$includePrefix) { throw 'Cannot identify the MSVC include prefix.' }
$override = Join-Path $BuildDirectory 'msvc-dependencies.cmake'
[IO.File]::WriteAllText($override, "set(CMAKE_CL_SHOWINCLUDES_PREFIX `"$includePrefix`")`n", [Text.UTF8Encoding]::new($false))
Remove-Item -LiteralPath $probeSource, $probeObject -Force
$configureArguments = @('-S', $projectDirectory, '-B', $BuildDirectory, '-G', 'Ninja',
    '-DCMAKE_BUILD_TYPE=Release', '-DREMOTE_CONNECTION_UI=ON',
    "-DCMAKE_PREFIX_PATH=$QtRoot",
    "-DQt6Svg_DIR=$SvgRoot/lib/cmake/Qt6Svg", "-DQBITRA_LRELEASE_EXECUTABLE=$LreleaseExecutable",
    "-DCMAKE_MAKE_PROGRAM=$NinjaExecutable", "-DCMAKE_USER_MAKE_RULES_OVERRIDE=$override")
$configureArguments += "-DQBITRA_MSVC_INCLUDE_PREFIX=$includePrefix"
$configureArguments += "-DQBITRA_VERSION_SUFFIX=$VersionSuffix"
if ($BuildTests) { $configureArguments += '-DBUILD_TESTING=ON' }
& cmake @configureArguments
if ($LASTEXITCODE) { throw "CMake configure failed: $LASTEXITCODE" }
$buildArguments = @('--build', $BuildDirectory, '--parallel', $Jobs)
if ($Clean) { $buildArguments += '--clean-first' }
& cmake @buildArguments
if ($LASTEXITCODE) { throw "Build failed: $LASTEXITCODE" }
Write-Output "Built $BuildDirectory/src/remote/Qbitra.exe"
