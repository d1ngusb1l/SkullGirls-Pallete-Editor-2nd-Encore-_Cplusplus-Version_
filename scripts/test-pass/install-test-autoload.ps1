# Points the DLL's Autoload at the test pass palette files, or puts your settings back.
# Run it with the game CLOSED: the DLL reads its settings once at start and saves them
# from the editor UI, which would overwrite this change while the game runs.
#
#   powershell -ExecutionPolicy Bypass -File scripts/test-pass/install-test-autoload.ps1 -GameDir "<game folder>"
#   powershell -ExecutionPolicy Bypass -File scripts/test-pass/install-test-autoload.ps1 -GameDir "<game folder>" -Restore
#
# Install: backs up PaletteEditorDLLConfig.json (beside SkullGirls.exe) once, then adds one
# Autoload row per test character and palette number (test-pass-plan.json "palettes"),
# replacing any row of yours for that same character and palette number. Clears old test
# palette files so the first match records native colors.
# Restore: copies the backup back (or removes the file if there was none) and deletes the backup.
# -GameDir defaults to the folder of SGPE_GAME_PATH.
param(
    [string]$GameDir='',
    [string]$Plan="$PSScriptRoot/test-pass-plan.json",
    [string]$OutputRoot="$PSScriptRoot/../../build/test-pass",
    [switch]$Restore,
    [switch]$Training   # only the characters of the plan's "training" list (write-training-pals.ps1)
)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/TestPassPal.ps1"
if(!$GameDir -and $env:SGPE_GAME_PATH){$GameDir=Split-Path -Parent $env:SGPE_GAME_PATH}
if(!$GameDir){throw 'Pass -GameDir: the folder that holds SkullGirls.exe and the d3d9.dll editor.'}
if(!(Test-Path -LiteralPath (Join-Path $GameDir 'SkullGirls.exe'))){throw "SkullGirls.exe not found in $GameDir."}
if(Get-Process SkullGirls -ErrorAction SilentlyContinue){throw 'Close the game first: the editor would overwrite its settings file on exit.'}
$config=Join-Path $GameDir 'PaletteEditorDLLConfig.json'
$backup="$config.test-pass-backup"
$absent="$config.test-pass-absent"

if($Restore) {
    if(Test-Path -LiteralPath $backup){Copy-Item -LiteralPath $backup -Destination $config -Force;Remove-Item -LiteralPath $backup;Write-Host "Restored $config"}
    elseif(Test-Path -LiteralPath $absent){if(Test-Path -LiteralPath $config){Remove-Item -LiteralPath $config};Remove-Item -LiteralPath $absent;Write-Host "Removed the test settings file (there was none before)."}
    else{Write-Host 'Nothing to restore: no test pass backup found.'}
    return
}

$planData=Get-Content -Raw -LiteralPath $Plan | ConvertFrom-Json
$root=[IO.Path]::GetFullPath($(if([IO.Path]::IsPathRooted($OutputRoot)){$OutputRoot}else{Join-Path (Get-Location) $OutputRoot}))
$autoload=Join-Path $root 'autoload'
$characters=$(if($Training){@($planData.training.PSObject.Properties.Name)}else{Get-TestPassCharacters $planData})
$palettes=@($planData.palettes | ForEach-Object {[int]$_})

if(!(Test-Path -LiteralPath $backup) -and !(Test-Path -LiteralPath $absent)) {
    if(Test-Path -LiteralPath $config){Copy-Item -LiteralPath $config -Destination $backup}else{New-Item -ItemType File $absent | Out-Null}
}
$settings=[ordered]@{CharPart='';Table='';AutoLoadPals=@()}
if(Test-Path -LiteralPath $config) {
    $existing=Get-Content -Raw -LiteralPath $config | ConvertFrom-Json
    $settings=[ordered]@{};foreach($p in $existing.PSObject.Properties){$settings[$p.Name]=$p.Value}
    if(!$settings.Contains('AutoLoadPals')){$settings.AutoLoadPals=@()}
}
$rows=@(@($settings.AutoLoadPals) | Where-Object {$_ -and !($characters -contains $_.CharName -and $palettes -contains [int]$_.PalNumber)})
foreach($c in $characters){foreach($n in $palettes){
    if($Training -and !(@($planData.training.$c)[$n])){continue}   # "" = native colors, no row
    $rows+=[ordered]@{CharName=$c;PalNumber=$n;PathToPal=(Join-Path $autoload ("{0}-p{1}.pal" -f $c,$n));Enabled=$true}
}}
$settings.AutoLoadPals=$rows
if(Test-Path -LiteralPath $autoload){Get-ChildItem -LiteralPath $autoload -File | Remove-Item}
New-Item -ItemType Directory -Force $autoload | Out-Null
[IO.File]::WriteAllText($config,(ConvertTo-TestPassJson $settings),(New-Object Text.UTF8Encoding($false)))
Write-Host "Autoload now covers $($characters -join ', ') on palette numbers $($palettes -join ', ')."
Write-Host "Your previous settings are saved; run this again with -Restore after the test pass."
