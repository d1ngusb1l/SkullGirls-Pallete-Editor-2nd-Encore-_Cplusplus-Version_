param([switch]$Package,[string]$Version='')
$ErrorActionPreference='Stop'
$repoRoot=Split-Path -Parent $PSScriptRoot
# Defaults to the version in ReleaseVersion.h so packages match the binaries' version resource.
if(!$Version){
    $versionHeader=Get-Content -LiteralPath (Join-Path $repoRoot 'ReleaseVersion.h') -Raw
    if($versionHeader -notmatch '#define SGPE_VERSION "(\d+\.\d+\.\d+)"'){throw 'ReleaseVersion.h must contain a numeric release version.'}
    $Version=$Matches[1]
}
$vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
if(!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio 2022 with Desktop development with C++ and the Windows SDK.' }
$msbuild=@(& $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild -find 'MSBuild/**/Bin/MSBuild.exe')[0]
if(!$msbuild) { throw 'MSBuild was not found.' }
$appOutput=Join-Path $repoRoot 'build/app/'
$testOutput=Join-Path $repoRoot 'build/tests/'
Push-Location $repoRoot
try {
    & $msbuild 'PalleteEditor/ImGui Standalone.vcxproj' /p:Configuration=Release /p:Platform=Win32 /p:TargetName=PaletteEditor-V1 "/p:OutDir=$appOutput" "/p:IntDir=$repoRoot/build/app-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Palette editor build failed.' }
    & $msbuild 'tests/PaletteDocumentTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/test-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Palette format test build failed.' }
    Push-Location $testOutput
    try {
        & (Join-Path $testOutput 'PaletteDocumentTests.exe')
        if($LASTEXITCODE -ne 0) { throw 'Palette format tests failed.' }
    } finally { Pop-Location }
    & $msbuild 'tests/BattleStatTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/battle-stat-test-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Battle stat test build failed.' }
    & (Join-Path $testOutput 'BattleStatTests.exe')
    if($LASTEXITCODE -ne 0) { throw 'Battle stat tests failed.' }
    & $msbuild 'tests/NativeRuleRuntimeTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/native-rule-test-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Native rule runtime test build failed.' }
    & (Join-Path $testOutput 'NativeRuleRuntimeTests.exe')
    if($LASTEXITCODE -ne 0) { throw 'Native rule runtime tests failed.' }
    & $msbuild 'tests/MoveRouteTrackerTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/move-route-test-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Move route tracker test build failed.' }
    & (Join-Path $testOutput 'MoveRouteTrackerTests.exe')
    if($LASTEXITCODE -ne 0) { throw 'Move route tracker tests failed.' }
    & $msbuild 'tests/PaletteEntryPatchTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/palette-entry-test-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Palette entry patch test build failed.' }
    & (Join-Path $testOutput 'PaletteEntryPatchTests.exe')
    if($LASTEXITCODE -ne 0) { throw 'Palette entry patch tests failed.' }
    & $msbuild 'tests/MoveContextServiceTests.vcxproj' /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/move-context-service-obj/" /m /v:minimal
    if($LASTEXITCODE -ne 0) { throw 'Move context service test build failed.' }
    & (Join-Path $testOutput 'MoveContextServiceTests.exe')
    if($LASTEXITCODE -ne 0) { throw 'Move context service tests failed.' }
    foreach($suite in @('StandaloneSessionTests','PalettePasteHistoryTests','PaletteRampTests','SpritePreviewGeometryTests','SpritePreviewFocusTests','SpritePngTests','SpriteAnimationTests')) {
        & $msbuild "tests/$suite.vcxproj" /p:Configuration=Release /p:Platform=Win32 "/p:OutDir=$testOutput" "/p:IntDir=$repoRoot/build/$suite-obj/" /m /v:minimal
        if($LASTEXITCODE -ne 0){throw "$suite build failed."}
        if($suite -in @('SpritePngTests','SpriteAnimationTests')) {
            & (Join-Path $testOutput "$suite.exe") (Join-Path $testOutput 'exports')
        } else { & (Join-Path $testOutput "$suite.exe") }
        if($LASTEXITCODE -ne 0){throw "$suite failed."}
    }
    if($Package) {
        if($Version -notmatch '^\d+\.\d+\.\d+(-[A-Za-z0-9.-]+)?$'){throw 'Invalid package version.'}
        $stage=Join-Path $repoRoot "dist/PaletteEditor-$version"
        New-Item -ItemType Directory -Force -Path $stage | Out-Null
        $files=@('PaletteEditor-V1.exe','groups.json','overlay-textures.json')
        foreach($file in $files) { Copy-Item -LiteralPath (Join-Path $appOutput $file) -Destination $stage }
        Copy-Item -LiteralPath (Join-Path $repoRoot 'README.md') -Destination $stage
        Copy-Item -LiteralPath (Join-Path $repoRoot 'docs/PAL-FORMAT.md') -Destination $stage
        Copy-Item -LiteralPath (Join-Path $repoRoot 'docs/STANDALONE-EDITOR.md') -Destination $stage
        $revision=(& git rev-parse HEAD).Trim()
        $sha=[Security.Cryptography.SHA256]::Create()
        $stream=[IO.File]::OpenRead((Join-Path $stage 'PaletteEditor-V1.exe'))
        try {$executableHash=[BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','')}
        finally {$stream.Dispose();$sha.Dispose()}
        $manifest=[ordered]@{version=$version;sourceCommit=$revision;workingTreeDirty=[bool](& git status --porcelain);gameBuild=26588330;executableSha256=$executableHash}
        $manifest | ConvertTo-Json | Set-Content (Join-Path $stage 'build-manifest.json')
        $releaseFiles=@($files+@('README.md','PAL-FORMAT.md','STANDALONE-EDITOR.md','build-manifest.json') | ForEach-Object { Join-Path $stage $_ })
        $zip=Join-Path $repoRoot "dist/PaletteEditor-$version.zip"
        . "$PSScriptRoot/ReleaseZip.ps1"
        New-ReleaseZip $releaseFiles $zip
        Write-Output "Created $zip"
    }
} finally { Pop-Location }
