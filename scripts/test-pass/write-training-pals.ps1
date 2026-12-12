# Writes the Training-mode test palettes once, from the fighters of the running match.
# Read-only on the game. Run install-test-autoload.ps1 -Training first (game closed), then
# start a Training match with the test characters on palettes 1 and 2 (palette numbers 0
# and 1) and run this. Autoload applies each file as soon as it appears.
#
#   powershell -ExecutionPolicy Bypass -File scripts/test-pass/write-training-pals.ps1 [-GamePath <exe>]
#
# The plan's "training" list maps each character to one recipe per palette number. The first
# sighting of a palette is cached as its native colors (install clears the cache), so running
# this again in a later match rewrites the same files from native colors and re-applies them.
param(
    [string]$Plan="$PSScriptRoot/test-pass-plan.json",
    [string]$GamePath='',
    [string]$OutputRoot="$PSScriptRoot/../../build/test-pass",
    [ValidateRange(1,600)][int]$WaitSeconds=120,
    [string[]]$Override=@()   # Character=recipe, e.g. Umbrella=umbrella-hunger (replaces the training list entry)
)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/TestPassPal.ps1"
. "$PSScriptRoot/../GameProcess.ps1"
if(!('TestPassRecorder' -as [type])){Add-Type -Path "$PSScriptRoot/TestPassRecorder.cs"}

$planData=Get-Content -Raw -LiteralPath $Plan | ConvertFrom-Json
$root=[IO.Path]::GetFullPath($(if([IO.Path]::IsPathRooted($OutputRoot)){$OutputRoot}else{Join-Path (Get-Location) $OutputRoot}))
$autoload=Join-Path $root 'autoload'
New-Item -ItemType Directory -Force $autoload | Out-Null

$game=Select-GameProcess $GamePath
# 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
$handle=[TestPassNative]::OpenProcess(0x410,$false,$game.Id)
if($handle -eq [IntPtr]::Zero){throw 'Could not open the game read-only.'}
try {
    $recorder=New-Object TestPassRecorder
    $recorder.ModuleBase=$game.MainModule.BaseAddress.ToInt64()
    $recorder.UseProcess($handle)
    if(!$recorder.SupportedBuild()){throw 'Unsupported game build (expected 26588330).'}
    $deadline=[DateTime]::UtcNow.AddSeconds($WaitSeconds)
    while($recorder.ActiveRoot() -eq 0){
        if([DateTime]::UtcNow -gt $deadline){throw "No match started within $WaitSeconds s."}
        Start-Sleep -Milliseconds 250
    }
    Start-Sleep -Seconds 1   # palettes are bound a moment after the match starts
    $snapshot=@(($recorder.SnapshotPalettes() | ConvertFrom-Json) | ForEach-Object {$_})
} finally {[void][TestPassNative]::CloseHandle($handle)}

$written=0
foreach($palette in $snapshot) {
    $character=[string]$palette.character;$number=[int]$palette.paletteIndex
    $list=$planData.training.$character
    if(!$list -or $number -ge @($list).Count){continue}
    $recipeId=@($list)[$number]
    foreach($o in $Override){$name,$id=$o -split '=',2;if($name -eq $character){$recipeId=$id}}
    if(!$recipeId){continue}   # "" = keep native colors
    $recipe=$planData.recipes.$recipeId
    if(!$recipe){throw "Plan refers to unknown recipe '$recipeId'."}
    $file=Join-Path $autoload ("{0}-p{1}.pal" -f $character,$number)
    $nativeFile=Join-Path $autoload ("native-{0}-p{1}.json" -f $character,$number)
    if(!(Test-Path -LiteralPath $nativeFile)){[IO.File]::WriteAllText($nativeFile,(ConvertTo-TestPassJson @($palette.colors)))}
    $native=[uint32[]]@(([IO.File]::ReadAllText($nativeFile) | ConvertFrom-Json) | ForEach-Object {$_})
    if($native.Count -ne @($palette.colors).Count){$native=$null}
    try {
        $pal=New-TestPal $palette $recipe $native
        Write-TestPassFileAtomic $file $pal.Bytes;++$written
        $marks=($pal.Markers.GetEnumerator() | ForEach-Object {"$($_.Key)=group $($_.Value)"}) -join ', '
        Write-Host ("slot {0}: {1} palette {2} -> {3} (schema {4}) {5}" -f $palette.slot,$character,$number,$recipeId,$pal.Version,$marks)
    } catch {Write-Host ("slot {0}: {1} palette {2} -> {3} FAILED: {4}" -f $palette.slot,$character,$number,$recipeId,$_.Exception.Message) -ForegroundColor Red}
}
$fighters=($snapshot | ForEach-Object {"$($_.character) p$($_.paletteIndex)"}) -join ', '
Write-Host "Fighters: $fighters. Wrote $written test palette(s) to $autoload."
