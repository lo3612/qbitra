# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612

param(
    [string]$QtRoot = $env:QTDIR,
    [string]$BuildDirectory = '',
    [string]$SvgRoot = '',
    [string]$DestinationDirectory = ''
)

# Deploy the Windows runtime, shared resources and notices.
$ErrorActionPreference = 'Stop'
$projectDirectory = Split-Path -Parent $PSScriptRoot
if (!$BuildDirectory) {
    $BuildDirectory = Join-Path (Split-Path -Parent $projectDirectory) ((Split-Path -Leaf $projectDirectory) + '-build/out')
}
if (!$SvgRoot) {
    $SvgRoot = $QtRoot
}
$sourceExecutable = Join-Path $BuildDirectory 'src/remote/Qbitra.exe'
$buildInfoPath = Join-Path $BuildDirectory 'build-info.json'
$buildInfo = Get-Content -LiteralPath $buildInfoPath -Raw | ConvertFrom-Json
if ((Get-Item -LiteralPath $sourceExecutable).VersionInfo.ProductVersion -ne $buildInfo.version) {
    throw 'The executable version does not match build-info.json. Rebuild before deploying.'
}
$targetDirectory = if ($DestinationDirectory) {
    [System.IO.Path]::GetFullPath($DestinationDirectory)
} else {
    Join-Path (Split-Path -Parent $projectDirectory) ((Split-Path -Leaf $projectDirectory) + '-build/package')
}
$executable = Join-Path $targetDirectory 'Qbitra.exe'
$deploymentTool = Join-Path $QtRoot 'bin/windeployqt.exe'
if ((Test-Path -LiteralPath $targetDirectory) -and
    @(Get-ChildItem -LiteralPath $targetDirectory -Force).Count) {
    throw 'The deployment directory must be empty. Select a new DestinationDirectory; older packages are preserved.'
}
$svgFiles = @(
    @{ Source = 'bin/Qt6Svg.dll'; Target = 'Qt6Svg.dll' },
    @{ Source = 'plugins/iconengines/qsvgicon.dll'; Target = 'iconengines/qsvgicon.dll' },
    @{ Source = 'plugins/imageformats/qsvg.dll'; Target = 'imageformats/qsvg.dll' }
)
foreach ($file in @($sourceExecutable, $deploymentTool) + @($svgFiles | ForEach-Object { Join-Path $SvgRoot $_.Source })) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Missing deployment input: $file"
    }
}

if ([System.IO.Path]::GetFullPath($sourceExecutable) -ne [System.IO.Path]::GetFullPath($executable)) {
    New-Item -ItemType Directory -Path $targetDirectory -Force | Out-Null
    Copy-Item -LiteralPath $sourceExecutable -Destination $executable -Force
}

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
Set-Content -LiteralPath (Join-Path $targetDirectory 'qt.conf') -Encoding ascii -Value "[Paths]`nPrefix=.`nPlugins=."

& python -B (Join-Path $projectDirectory 'tools/check_artwork_notices.py')
if ($LASTEXITCODE) { throw 'The artwork inputs differ from their license records.' }

# Preserve the source-tree notice layout so relative links continue to work.
foreach ($name in @('AUTHORS', 'COPYING', 'COPYING.GPLv2', 'COPYING.GPLv3', 'THIRD_PARTY_NOTICES.md')) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory $name) -Destination (Join-Path $targetDirectory $name) -Force
}
# The release SBOM belongs at the package root beside package-manifest.json;
# the embedded and deployed copies are compared by --verify-license-bundle below.
$sbomName = 'Qbitra.spdx.json'
$sbomSource = Join-Path $projectDirectory $sbomName
if (!(Test-Path -LiteralPath $sbomSource -PathType Leaf)) {
    throw "Missing release SBOM: $sbomSource"
}
Copy-Item -LiteralPath $sbomSource -Destination (Join-Path $targetDirectory $sbomName) -Force
$noticeDirectory = Join-Path $targetDirectory 'third_party/qt'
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
$creditsDirectory = Join-Path $targetDirectory 'src/gui'
New-Item -ItemType Directory -Path $creditsDirectory -Force | Out-Null
foreach ($name in @('thanks.html', 'translators.html')) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory "src/gui/$name") -Destination $creditsDirectory -Force
}
New-Item -ItemType Directory -Path $noticeDirectory -Force | Out-Null
foreach ($name in @('NOTICES.txt', 'qt-runtime-manifest.json', 'qt-runtime-provenance.json',
        'config_qtbase.opt.txt', 'config_qtbase.summary.txt', 'source-delivery.json', 'README.md')) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory "third_party/qt/$name") -Destination (Join-Path $noticeDirectory $name) -Force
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
Copy-Item -LiteralPath (Join-Path $projectDirectory 'third_party/README.md') `
    -Destination (Join-Path $targetDirectory 'third_party/README.md') -Force
$upstreamNoticeDirectory = Join-Path $targetDirectory 'third_party/qbittorrent'
New-Item -ItemType Directory -Path $upstreamNoticeDirectory -Force | Out-Null
foreach ($name in @('COPYING', 'README.md')) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory "third_party/qbittorrent/$name") `
        -Destination $upstreamNoticeDirectory -Force
}
Copy-Item -LiteralPath (Join-Path $projectDirectory 'README.md') -Destination $targetDirectory -Force
$documentationDirectory = Join-Path $targetDirectory 'doc'
New-Item -ItemType Directory -Path $documentationDirectory -Force | Out-Null
foreach ($name in @('distribution.md', 'qt-source-build.md', 'development.md', 'changelog.md', 'upstream-parity.md', 'upstream-reference.md')) {
    Copy-Item -LiteralPath (Join-Path $projectDirectory "doc/$name") -Destination $documentationDirectory -Force
}
$readmeImages = Join-Path $projectDirectory 'doc/images'
if (Test-Path -LiteralPath $readmeImages) {
    Copy-Item -LiteralPath $readmeImages -Destination $documentationDirectory -Recurse -Force
}
$readmeLogoDirectory = Join-Path $targetDirectory 'src/remote'
New-Item -ItemType Directory -Path $readmeLogoDirectory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $projectDirectory 'src/remote/qbitra.svg') -Destination $readmeLogoDirectory -Force
& python -B (Join-Path $projectDirectory 'tools/verify_qt_runtime_provenance.py') `
    --qt-root $QtRoot --svg-root $SvgRoot --runtime $targetDirectory
if ($LASTEXITCODE) { throw 'Qt runtime provenance verification failed.' }
& python -B -c 'import subprocess, sys; sys.exit(subprocess.call(sys.argv[1:], creationflags=0x08000000))' `
    $executable --verify-license-bundle $targetDirectory
if ($LASTEXITCODE) { throw 'Embedded and deployed license documents differ. Rebuild Qbitra before deploying.' }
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
