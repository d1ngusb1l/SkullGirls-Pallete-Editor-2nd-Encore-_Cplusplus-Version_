# One guided in-game test pass for the open palette-rule and resource-research work.
# Read-only on the game: it never writes game memory. It does write test .pal files that
# the DLL's Autoload picks up (see install-test-autoload.ps1) and a bundle under build/.
#
#   powershell -ExecutionPolicy Bypass -File scripts/test-pass/record-test-pass.ps1
#   ... -Session B            only one session (A, B or C)
#   ... -From B3              start at a step and continue from there
#   ... -Quick                only the essential steps ("core" in the plan)
#
# Keys (work while the game has focus):
#   F8  next step          F7  redo this step (the earlier take is kept and marked)
#   F9  marker              F10 looked right     F11 looked wrong
#
# -ChatControl also accepts the same commands from build/test-pass/control/command.txt
# ("next", "redo", "marker", "pass", "fail"; read and deleted within a frame) and keeps the
# current step in build/test-pass/control/status.json, so a helper can drive the run from chat.
#
# Each step is one gzip'd JSON-lines file in the format of capture-battle-stats.ps1, so
# analyze-battle-stats.py reads the battle steps directly. At the end the bundle is zipped:
# build/test-pass/<time>.zip. Share that zip; nothing else is needed.
param(
    [string]$Plan="$PSScriptRoot/test-pass-plan.json",
    [string]$Session='',
    [string]$From='',
    [string]$GamePath='',
    [string]$OutputRoot="$PSScriptRoot/../../build/test-pass",
    [ValidateRange(10,200)][int]$IntervalMs=33,
    [switch]$NoSpeech,
    [switch]$ChatControl,
    [switch]$Quick,
    [switch]$NoOffline
)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/TestPassPal.ps1"
. "$PSScriptRoot/../GameProcess.ps1"
if(!('TestPassRecorder' -as [type])){Add-Type -Path "$PSScriptRoot/TestPassRecorder.cs"}

$planData=Get-Content -Raw -LiteralPath $Plan | ConvertFrom-Json
$sessions=@($planData.sessions | Where-Object {($Session -and $_.id -eq $Session) -or (!$Session -and !$_.onlyWhenNamed)})   # onlyWhenNamed: retests run with -Session
if(!$sessions){throw "No session '$Session' in the plan."}
$queue=@();$started=!$From
foreach($s in $sessions){foreach($step in $s.steps){if(!$started -and $step.id -like "$From*"){$started=$true};if($started -and (!$Quick -or $step.core)){$queue+=,@($s,$step)}}}
if(!$queue){throw "No step matches '$From'."}

$root=[IO.Path]::GetFullPath($(if([IO.Path]::IsPathRooted($OutputRoot)){$OutputRoot}else{Join-Path (Get-Location) $OutputRoot}))
$autoload=Join-Path $root 'autoload'
$stamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')
$bundle=Join-Path $root $stamp
New-Item -ItemType Directory -Force $bundle,$autoload | Out-Null

$voice=$null
if(!$NoSpeech){try{Add-Type -AssemblyName System.Speech;$voice=New-Object System.Speech.Synthesis.SpeechSynthesizer;$voice.Rate=1}catch{$voice=$null}}
function Announce([string]$Title,[string[]]$Lines,[string]$Spoken) {
    Write-Host ''
    Write-Host ('=' * 72) -ForegroundColor DarkGray
    Write-Host $Title -ForegroundColor Cyan
    foreach($l in $Lines){Write-Host "  $l"}
    Write-Host '  F8 next   F7 redo   F9 marker   F10 right   F11 wrong' -ForegroundColor DarkGray
    try{[Console]::Beep(880,120)}catch{}
    if($voice -and $Spoken){$voice.SpeakAsync($Spoken) | Out-Null}
}

$game=Select-GameProcess $GamePath
$moduleBase=$game.MainModule.BaseAddress.ToInt64()
# 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
$handle=[TestPassNative]::OpenProcess(0x410,$false,$game.Id)
if($handle -eq [IntPtr]::Zero){throw 'Could not open the game read-only.'}
$recorder=New-Object TestPassRecorder
$recorder.ModuleBase=$moduleBase;$recorder.IntervalMs=$IntervalMs
$recorder.UseProcess($handle)
$controlDir=Join-Path $root 'control'
if($ChatControl){
    New-Item -ItemType Directory -Force $controlDir | Out-Null
    $recorder.ControlPath=Join-Path $controlDir 'command.txt'
    if(Test-Path -LiteralPath $recorder.ControlPath){Remove-Item -LiteralPath $recorder.ControlPath}
}
function Write-Status($Fields){if($ChatControl){[IO.File]::WriteAllText((Join-Path $controlDir 'status.json'),(ConvertTo-TestPassJson $Fields))}}
$recorder.Log=[Action[string]]{param($t)Write-Host "  $t" -ForegroundColor Yellow}
if(!$recorder.SupportedBuild()){[void][TestPassNative]::CloseHandle($handle);throw 'Unsupported game build (expected 26588330); nothing recorded.'}

# Test palettes: one file per character and palette number, rewritten only when its content
# changes (or when a step asks to reapply), so Autoload re-applies exactly at step changes.
$palLog=@()
function Update-TestPals($SessionData,$Step) {
    $script:palLog+=@(Update-TestPassPalettes -PlanData $planData -SessionData $SessionData -Step $Step -SnapshotJson $recorder.SnapshotPalettes() -AutoloadDir $autoload -BundleDir $bundle)
}

$results=@();$index=0;$take=@{};$currentSession=''
try {
    while($index -lt $queue.Count) {
        $sessionData=$queue[$index][0];$step=$queue[$index][1]
        if($sessionData.id -ne $currentSession) {
            $currentSession=$sessionData.id
            Announce "Session $($sessionData.id): $($sessionData.title)" @($sessionData.setup) "Session $($sessionData.id). $($sessionData.title)"
        }
        $take[$step.id]=1+[int]$take[$step.id]
        $n=$take[$step.id]
        Announce "[$($index+1)/$($queue.Count)] $($step.id)  ($([string]::Join(', ',@($step.covers))))" @($step.do) $step.say
        Write-Status ([ordered]@{state='recording';index=$index+1;total=$queue.Count;step=$step.id;take=$n;session=$sessionData.id;sessionSetup=$sessionData.setup;do=@($step.do);bundle=$bundle})
        $part=0;$outcome=''
        do {
            ++$part
            $waited=$recorder.WaitForMatch()
            if($waited -ne 'match'){$outcome=$waited;break}
            Update-TestPals $sessionData $step
            $suffix=$(if($n -gt 1){"-take$n"}else{''})+$(if($part -gt 1){"-part$part"}else{''})
            $path=Join-Path $bundle ("{0:D2}-{1}{2}.jsonl.gz" -f ($index+1),$step.id,$suffix)
            $stepJson=ConvertTo-TestPassJson ([ordered]@{id=$step.id;session=$sessionData.id;take=$n;part=$part;covers=@($step.covers);battle=[bool]$step.battle})
            $seconds=$(if($step.seconds){[int]$step.seconds*3}else{180})
            $outcome=$recorder.RunStep($path,$stepJson,$seconds)
            if(Test-Path -LiteralPath $path){$results+=[ordered]@{step=$step.id;take=$n;part=$part;file=(Split-Path -Leaf $path);outcome=$outcome}}
            if($outcome -eq 'match-ended'){Write-Host '  Match ended; recording resumes in the next match (F8 skips ahead).' -ForegroundColor DarkYellow}
            if($outcome -eq 'timeout'){Write-Host '  Step time limit reached; moving on.' -ForegroundColor DarkYellow}
        } while($outcome -eq 'match-ended')
        if($outcome -eq 'no-game'){Write-Host 'The game closed; stopping.' -ForegroundColor Red;break}
        if($outcome -ne 'redo'){++$index}
    }
} finally {
    [void][TestPassNative]::CloseHandle($handle)
    Write-Status ([ordered]@{state='finished';bundle=$bundle;zip="$bundle.zip"})
    $summary=[ordered]@{format='sgpe-test-pass-bundle';version=1;gameBuild=26588330;utc=$stamp;plan=(Split-Path -Leaf $Plan)
        session=$Session;from=$From;files=$results;palettes=$palLog}
    [IO.File]::WriteAllText((Join-Path $bundle 'session.json'),(ConvertTo-TestPassJson $summary))
    Copy-Item -LiteralPath $Plan -Destination (Join-Path $bundle 'test-pass-plan.json') -Force
}

# Offline extras, all read-only: taunt archive leads (#23) and battle-stat ranking (#24).
$python=$null;foreach($name in 'py','python','python3'){if(Get-Command $name -ErrorAction SilentlyContinue){$python=$name;break}}
if(!$NoOffline -and $python) {
    $repo=(Resolve-Path "$PSScriptRoot/../..").ProviderPath
    $gameDir=Split-Path -Parent $game.Path
    $inventory=Join-Path $root 'foit-inventory'
    try {
        Write-Host 'Offline: taunt archive leads (reads the game archives, read-only)...' -ForegroundColor Cyan
        & $python "$repo/scripts/investigate-foit-resources.py" $gameDir $inventory bigband robofortune squigly cerebella peacock parasoul eliza marie blackdahlia umbrella 2>&1 | Out-File (Join-Path $bundle 'foit-inventory.log') -Encoding utf8
        & $python "$repo/scripts/find-taunt-leads.py" $inventory 2>&1 | Out-File (Join-Path $bundle 'taunt-leads.txt') -Encoding utf8
        if(Test-Path (Join-Path $inventory 'taunt-leads.json')){Copy-Item (Join-Path $inventory 'taunt-leads.json') $bundle}
    } catch {Write-Host "  Taunt leads failed: $($_.Exception.Message)" -ForegroundColor DarkYellow}
    $battle=@(Get-ChildItem -LiteralPath $bundle -Filter '*battle*.jsonl.gz' | ForEach-Object {$_.FullName})
    if($battle -and (Test-Path "$repo/scripts/analyze-battle-stats.py")) {
        try{& $python "$repo/scripts/analyze-battle-stats.py" @battle 2>&1 | Out-File (Join-Path $bundle 'battle-stats-analysis.txt') -Encoding utf8}
        catch{Write-Host "  Battle-stat analysis failed: $($_.Exception.Message)" -ForegroundColor DarkYellow}
    }
} elseif(!$NoOffline) {
    Write-Host 'Python not found: skipped the offline taunt leads and battle-stat ranking (the bundle still has the captures).' -ForegroundColor DarkYellow
}

if($python){
    try{& $python "$PSScriptRoot/analyze-test-pass.py" $bundle --out (Join-Path $bundle 'report.md') 2>&1 | Out-Null}
    catch{Write-Host "  Report failed: $($_.Exception.Message)" -ForegroundColor DarkYellow}
}

$zip="$bundle.zip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
if(Test-Path -LiteralPath $zip){Remove-Item -LiteralPath $zip}
[IO.Compression.ZipFile]::CreateFromDirectory($bundle,$zip)
Write-Host ''
Write-Host "Done. Share this file: $zip" -ForegroundColor Green
