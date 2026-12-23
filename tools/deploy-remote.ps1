# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612

param(
    [string]$QtRoot = $env:QTDIR,
    [string]$BuildDirectory = '',
    [string]$SvgRoot = '',
    [string]$DestinationDirectory = '',
    [string]$ReviewedRuntimeDirectory = '',
    [switch]$DevelopmentOnly
)

# Deploy the Windows runtime, shared resources and notices.
$ErrorActionPreference = 'Stop'
if ($ReviewedRuntimeDirectory -and $DevelopmentOnly) {
    throw 'ReviewedRuntimeDirectory and DevelopmentOnly are mutually exclusive.'
}
$reviewedMode = [bool]$ReviewedRuntimeDirectory
$projectDirectory = Split-Path -Parent $PSScriptRoot
function Test-PathInside([string]$Candidate, [string]$Root) {
    $candidatePath = [IO.Path]::GetFullPath($Candidate).TrimEnd([IO.Path]::DirectorySeparatorChar, [IO.Path]::AltDirectorySeparatorChar)
    $rootPath = [IO.Path]::GetFullPath($Root).TrimEnd([IO.Path]::DirectorySeparatorChar, [IO.Path]::AltDirectorySeparatorChar)
    return $candidatePath.Equals($rootPath, [StringComparison]::OrdinalIgnoreCase) -or
        $candidatePath.StartsWith($rootPath + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)
}
function Assert-NoReparsePoint([string]$Path, [string]$Description) {
    $item = Get-Item -LiteralPath $Path -Force
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "$Description must not be a reparse point: $Path"
    }
    if ($item.PSIsContainer) {
        $pending = [Collections.Generic.Stack[string]]::new()
        $pending.Push($Path)
        while ($pending.Count) {
            foreach ($child in Get-ChildItem -LiteralPath $pending.Pop() -Force) {
                if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                    throw "$Description contains a reparse point: $($child.FullName)"
                }
                if ($child.PSIsContainer) { $pending.Push($child.FullName) }
            }
        }
    }
}
# Validate the authoritative SBOM, mapping and embedded resources before runtime checks or writes.
& python -I (Join-Path $projectDirectory 'tools/check_release_sbom.py') --root $projectDirectory
if ($LASTEXITCODE) { throw 'Release SBOM or embedded legal resources are inconsistent.' }
if (!$BuildDirectory) {
    $BuildDirectory = Join-Path (Split-Path -Parent $projectDirectory) ((Split-Path -Leaf $projectDirectory) + '-build/out')
}
if (!$SvgRoot) {
    $SvgRoot = $QtRoot
}
$sourceExecutable = Join-Path $BuildDirectory 'src/remote/Qbitra.exe'
$buildInfoPath = Join-Path $BuildDirectory 'build-info.json'
$buildInfo = Get-Content -LiteralPath $buildInfoPath -Raw | ConvertFrom-Json
if (!(Test-Path -LiteralPath $sourceExecutable -PathType Leaf)) {
    throw "Missing deployment input: $sourceExecutable"
}
if ((Get-Item -LiteralPath $sourceExecutable).VersionInfo.ProductVersion -ne $buildInfo.version) {
    throw 'The executable version does not match build-info.json. Rebuild before deploying.'
}
$targetDirectory = if ($DestinationDirectory) {
    [System.IO.Path]::GetFullPath($DestinationDirectory)
} else {
    Join-Path (Split-Path -Parent $projectDirectory) ((Split-Path -Leaf $projectDirectory) + '-build/package')
}
$executable = Join-Path $targetDirectory 'Qbitra.exe'
$reviewedRoot = ''
$reviewedRuntimePaths = @()
if ($reviewedMode) {
    $reviewedRoot = [System.IO.Path]::GetFullPath($ReviewedRuntimeDirectory)
    if (!(Test-Path -LiteralPath $reviewedRoot -PathType Container)) {
        throw "Missing reviewed runtime directory: $reviewedRoot"
    }
    Assert-NoReparsePoint $reviewedRoot 'The reviewed runtime directory'
    if ((Test-PathInside $targetDirectory $reviewedRoot) -or (Test-PathInside $reviewedRoot $targetDirectory)) {
        throw 'The reviewed runtime source and deployment target paths must not overlap.'
    }
    & python -I (Join-Path $projectDirectory 'tools/verify_runtime_licenses.py') --runtime $reviewedRoot
    if ($LASTEXITCODE) { throw 'Reviewed runtime license verification failed.' }
    $qtManifest = Get-Content -LiteralPath (Join-Path $projectDirectory 'third_party/qt/qt-runtime-manifest.json') -Raw | ConvertFrom-Json
    $windowsManifest = Get-Content -LiteralPath (Join-Path $projectDirectory 'third_party/windows/runtime-manifest.json') -Raw | ConvertFrom-Json
    $reviewedRuntimePaths = @(@($qtManifest.runtime) + @($windowsManifest.runtime) | ForEach-Object { [string]$_.path })
    if (!$reviewedRuntimePaths.Count) {
        throw 'The reviewed runtime manifests list no DLLs.'
    }
    foreach ($relativePath in $reviewedRuntimePaths) {
        $reviewedFile = Join-Path $reviewedRoot $relativePath
        if (!(Test-Path -LiteralPath $reviewedFile -PathType Leaf)) {
            throw "Missing reviewed runtime input: $reviewedFile"
        }
        Assert-NoReparsePoint $reviewedFile 'The reviewed runtime input'
    }
}
if (Test-Path -LiteralPath $targetDirectory) {
    Assert-NoReparsePoint $targetDirectory 'The deployment directory'
    if (@(Get-ChildItem -LiteralPath $targetDirectory -Force).Count) {
        throw 'The deployment directory must be empty. Select a new DestinationDirectory; older packages are preserved.'
    }
}
$deploymentTool = ''
$svgFiles = @()
if (!$reviewedMode) {
    $deploymentTool = Join-Path $QtRoot 'bin/windeployqt.exe'
    $svgFiles = @(
        @{ Source = 'bin/Qt6Svg.dll'; Target = 'Qt6Svg.dll' },
        @{ Source = 'plugins/iconengines/qsvgicon.dll'; Target = 'iconengines/qsvgicon.dll' },
        @{ Source = 'plugins/imageformats/qsvg.dll'; Target = 'imageformats/qsvg.dll' }
    )
    foreach ($file in @($deploymentTool) + @($svgFiles | ForEach-Object { Join-Path $SvgRoot $_.Source })) {
        if (!(Test-Path -LiteralPath $file -PathType Leaf)) {
            throw "Missing deployment input: $file"
        }
    }
}

if ([System.IO.Path]::GetFullPath($sourceExecutable) -ne [System.IO.Path]::GetFullPath($executable)) {
    New-Item -ItemType Directory -Path $targetDirectory -Force | Out-Null
    Copy-Item -LiteralPath $sourceExecutable -Destination $executable -Force
}

if ($reviewedMode) {
    # Reuse only the reviewed runtime DLLs; never query or redeploy the current SDK.
    foreach ($relativePath in $reviewedRuntimePaths) {
        $destination = Join-Path $targetDirectory $relativePath
        New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $reviewedRoot $relativePath) -Destination $destination -Force
    }
} else {
    # The reviewed client and Qt standard-control catalogs are embedded in Qbitra;
    # do not collect unrelated translation files from the installed Qt directory.
    & $deploymentTool --release --no-compiler-runtime --no-translations --no-patchqt `
        --no-system-d3d-compiler --no-system-dxc-compiler --dir $targetDirectory $executable
    if ($LASTEXITCODE -ne 0) {
        throw "windeployqt failed with exit code $LASTEXITCODE"
    }

    # QtSvg may have been built separately from Qt; windeployqt from QtRoot cannot
    # discover those plugins. Preserve their required plugin-type subdirectories.
    foreach ($file in $svgFiles) {
        $destination = Join-Path $targetDirectory $file.Target
        New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $SvgRoot $file.Source) -Destination $destination -Force
    }
}
Set-Content -LiteralPath (Join-Path $targetDirectory 'qt.conf') -Encoding ascii -Value "[Paths]`nPrefix=.`nPlugins=."

& python -I (Join-Path $projectDirectory 'tools/check_artwork_notices.py')
if ($LASTEXITCODE) { throw 'The artwork inputs differ from their license records.' }

# Canonical relative paths are used by offline navigation and deployment; the build validator checks the full inventory.
$legalDocuments = @(
    'AUTHORS', 'COPYING', 'COPYING.GPLv2', 'COPYING.GPLv3',
    'THIRD_PARTY_NOTICES.md', 'Qbitra.spdx.json', 'README.md',
    'src/gui/thanks.html', 'src/gui/translators.html',
    'third_party/README.md', 'third_party/qbittorrent/COPYING', 'third_party/qbittorrent/README.md',
    'third_party/qt/NOTICES.txt', 'third_party/qt/README.md',
    'third_party/qt/source-delivery.json', 'third_party/qt/qt-runtime-manifest.json',
    'third_party/qt/qt-runtime-provenance.json', 'third_party/qt/config_qtbase.opt.txt',
    'third_party/qt/config_qtbase.summary.txt', 'third_party/artwork/ARTWORK_NOTICES.txt',
    'third_party/artwork/README.md', 'third_party/artwork/artwork-manifest.json',
    'third_party/qt-translations/QT_TRANSLATIONS_NOTICES.txt', 'third_party/qt-translations/README.md',
    'third_party/windows/WINDOWS_RUNTIME_NOTICES.txt', 'third_party/windows/README.md',
    'doc/distribution.md', 'doc/qt-source-build.md', 'doc/development.md',
    'doc/changelog.md', 'doc/upstream-parity.md', 'doc/upstream-reference.md'
)
foreach ($name in $legalDocuments) {
    $destination = Join-Path $targetDirectory $name
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $projectDirectory $name) -Destination $destination -Force
}
$standardLicenseDirectory = Join-Path $targetDirectory 'LICENSES'
New-Item -ItemType Directory -Path $standardLicenseDirectory -Force | Out-Null
# Keep this inventory aligned with AboutDialog::verifyLegalDocuments and qbitra_legal.qrc.
$standardLicenses = @(
    'BSD-2-Clause.txt', 'CC-BY-4.0.txt', 'GPL-2.0-or-later.txt',
    'GPL-3.0-only.txt', 'GPL-3.0-or-later.txt', 'LGPL-3.0-only.txt',
    'LGPL-3.0-or-later.txt', 'LicenseRef-Artwork-Notices.txt',
    'LicenseRef-GNU-License-Document.txt', 'LicenseRef-LGPL-version-unspecified.txt',
    'LicenseRef-Qt-Commercial.txt', 'LicenseRef-Qt-Notices.txt', 'MIT.txt'
)
$licenseInputs = @(Get-ChildItem -LiteralPath (Join-Path $projectDirectory 'LICENSES') -File)
if (Compare-Object -ReferenceObject $standardLicenses -DifferenceObject @($licenseInputs.Name)) {
    throw 'The standard license inventory changed. Update the embedded and deployed license lists together.'
}
foreach ($name in $standardLicenses) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory "LICENSES/$name") -Destination $standardLicenseDirectory -Force
}
$artworkDirectory = Join-Path $targetDirectory 'third_party/artwork'
New-Item -ItemType Directory -Path $artworkDirectory -Force | Out-Null
Get-ChildItem -LiteralPath (Join-Path $projectDirectory 'third_party/artwork') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $artworkDirectory $_.Name) -Force
}
$translationNoticeDirectory = Join-Path $targetDirectory 'third_party/qt-translations'
New-Item -ItemType Directory -Path $translationNoticeDirectory -Force | Out-Null
Get-ChildItem -LiteralPath (Join-Path $projectDirectory 'third_party/qt-translations') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $translationNoticeDirectory $_.Name) -Force
}
$translationSourceDirectory = Join-Path $targetDirectory 'src/remote/translations'
New-Item -ItemType Directory -Path $translationSourceDirectory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $projectDirectory 'src/remote/translations/qtbase_zh_CN.ts') `
    -Destination (Join-Path $translationSourceDirectory 'qtbase_zh_CN.ts') -Force
$windowsNoticeDirectory = Join-Path $targetDirectory 'third_party/windows'
New-Item -ItemType Directory -Path $windowsNoticeDirectory -Force | Out-Null
Get-ChildItem -LiteralPath (Join-Path $projectDirectory 'third_party/windows') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $windowsNoticeDirectory -Force
}
$documentationDirectory = Join-Path $targetDirectory 'doc'
New-Item -ItemType Directory -Path $documentationDirectory -Force | Out-Null
Get-ChildItem -LiteralPath (Join-Path $projectDirectory 'doc') -File -Filter '*.md' | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $documentationDirectory $_.Name) -Force
}
$readmeImages = Join-Path $projectDirectory 'doc/images'
if (Test-Path -LiteralPath $readmeImages) {
    Copy-Item -LiteralPath $readmeImages -Destination $documentationDirectory -Recurse -Force
}
$readmeLogoDirectory = Join-Path $targetDirectory 'src/remote'
New-Item -ItemType Directory -Path $readmeLogoDirectory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $projectDirectory 'src/remote/qbitra.svg') -Destination $readmeLogoDirectory -Force
if ($reviewedMode) {
    & python -I (Join-Path $projectDirectory 'tools/verify_runtime_licenses.py') --runtime $targetDirectory
    if ($LASTEXITCODE) { throw 'Reviewed runtime license verification failed.' }
} elseif (!$DevelopmentOnly) {
    & python -I (Join-Path $projectDirectory 'tools/verify_qt_runtime_provenance.py') `
        --qt-root $QtRoot --svg-root $SvgRoot --runtime $targetDirectory
    if ($LASTEXITCODE) { throw 'Qt runtime provenance verification failed.' }
}
& python -I -c 'import subprocess, sys; sys.exit(subprocess.call(sys.argv[1:], creationflags=0x08000000))' `
    $executable --verify-license-bundle $targetDirectory
if ($LASTEXITCODE) { throw 'Embedded and deployed license documents differ. Rebuild Qbitra before deploying.' }
if ($DevelopmentOnly) {
    $developmentMarker = [ordered]@{
        developmentOnly = $true
        redistributable = $false
        version = $buildInfo.version
        sourceRevision = $buildInfo.sourceRevision
        runtimePolicy = 'unreviewed-sdk'
    }
    [IO.File]::WriteAllText((Join-Path $targetDirectory 'dev-only.json'), ($developmentMarker | ConvertTo-Json -Depth 4), [Text.UTF8Encoding]::new($false))
}
Copy-Item -LiteralPath $buildInfoPath -Destination (Join-Path $targetDirectory 'build-info.json')
$sourceManifest = [ordered]@{ project = 'Qbitra'; version = $buildInfo.version; upstreamBaseline = $buildInfo.upstreamBaseline; build = $buildInfo; files = @() }
$packagePrefix = $targetDirectory.TrimEnd([IO.Path]::DirectorySeparatorChar, [IO.Path]::AltDirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
$sourceManifest.files = @(Get-ChildItem -LiteralPath $targetDirectory -Recurse -File |
    Where-Object { $_.Name -ne 'package-manifest.json' } | ForEach-Object {
    if (!$_.FullName.StartsWith($packagePrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Deployment file is outside the package directory: $($_.FullName)"
    }
    [ordered]@{ path = $_.FullName.Substring($packagePrefix.Length).Replace('\', '/'); sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant() }
})
$sourceManifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $targetDirectory 'package-manifest.json') -Encoding utf8
Write-Output "Windows runtime, SVG plugins and notices deployed beside $executable"
