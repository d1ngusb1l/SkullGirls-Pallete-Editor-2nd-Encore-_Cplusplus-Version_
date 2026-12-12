# Always-on match logger: no steps, no keys, no prompts. Read-only on the game.
# Attaches to the running SkullGirls.exe (Steam install or a separate game copy) and writes
# one gzip'd JSON-lines file per match (live or replay playback) in the step-file format of
# record-test-pass.ps1, so analyze-test-pass.py and analyze-battle-stats.py read it unchanged.
#
#   powershell -ExecutionPolicy Bypass -File scripts/test-pass/log-matches.ps1 [-GamePath <exe>]
#
# Control files in <OutputRoot>/control/ (all optional):
#   label.txt    text copied into the next match file's meta (e.g. the replay being played)
#   command.txt  "marker" adds a marker, "next" closes the current match file
#   stop         ends the logger once the current match file is closed (write "next" too to
#                stop at once)
# Waits for the game, and re-attaches when it restarts. Stops only through the stop file.
param(
    [string]$GamePath='',
    [string]$OutputRoot="$PSScriptRoot/../../build/test-pass",
    [ValidateRange(10,200)][int]$IntervalMs=33,
    [ValidateRange(10,3600)][int]$MaxMatchSeconds=900
)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/TestPassPal.ps1"
. "$PSScriptRoot/../GameProcess.ps1"
if(!('TestPassRecorder' -as [type])){Add-Type -Path "$PSScriptRoot/TestPassRecorder.cs"}

$root=[IO.Path]::GetFullPath($(if([IO.Path]::IsPathRooted($OutputRoot)){$OutputRoot}else{Join-Path (Get-Location) $OutputRoot}))
$bundle=Join-Path $root ('log-'+[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss'))
$control=Join-Path $root 'control'
New-Item -ItemType Directory -Force $bundle,$control | Out-Null
$labelPath=Join-Path $control 'label.txt'
$stopPath=Join-Path $control 'stop'
foreach($p in @((Join-Path $control 'command.txt'),$stopPath)){if(Test-Path -LiteralPath $p){Remove-Item -LiteralPath $p}}

# Waits for the game and re-attaches after it restarts (rlrun starts one game per replay).
function Wait-Game {
    while(!(Test-Path -LiteralPath $stopPath)) {
        try{return Select-GameProcess $GamePath}catch{Start-Sleep -Milliseconds 500}
    }
    return $null
}
Write-Host "Logging every match to $bundle"
$index=0;$handle=[IntPtr]::Zero
try {
    while($true) {
        $game=Wait-Game;if(!$game){break}
        Start-Sleep -Seconds 2   # let the game map its image
        # 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
        $handle=[TestPassNative]::OpenProcess(0x410,$false,$game.Id)
        if($handle -eq [IntPtr]::Zero){throw 'Could not open the game read-only.'}
        $recorder=New-Object TestPassRecorder
        $recorder.ModuleBase=$game.MainModule.BaseAddress.ToInt64();$recorder.IntervalMs=$IntervalMs
        $recorder.UseProcess($handle)
        $recorder.KeyDown=[Func[int,bool]]{param($k)$false}   # keys off: control files only
        $recorder.TrackOverlays=$true   # overlay header + records per sample (trace-overlays.py)
        $recorder.ControlPath=Join-Path $control 'command.txt'
        $recorder.Log=[Action[string]]{param($t)Write-Host "  $t"}
        if(!$recorder.SupportedBuild()){throw 'Unsupported game build (expected 26588330); nothing recorded.'}
        Write-Host "Attached to game process $($game.Id)"
        while(!(Test-Path -LiteralPath $stopPath)) {
            $label=''
            if(Test-Path -LiteralPath $labelPath){$label=([IO.File]::ReadAllText($labelPath)).Trim()}
            $id='match-{0:D3}' -f ($index+1)
            $file=Join-Path $bundle "$id.jsonl.gz"
            $step=ConvertTo-TestPassJson ([ordered]@{id=$id;label=$label;startedUtc=[DateTime]::UtcNow.ToString('o')})
            $reason=$recorder.RunStep($file,$step,$MaxMatchSeconds)
            if(Test-Path -LiteralPath $file){++$index;Write-Host "$id closed ($reason) $label"}
            if($reason -eq 'no-game'){break}
            if($reason -eq 'match-ended'){Start-Sleep -Milliseconds 500}
        }
        [void][TestPassNative]::CloseHandle($handle);$handle=[IntPtr]::Zero
        if(Test-Path -LiteralPath $stopPath){break}
        try{$game.WaitForExit(10000)|Out-Null}catch{}
    }
} finally {
    if($handle -ne [IntPtr]::Zero){[void][TestPassNative]::CloseHandle($handle)}
    Write-Host "Logger stopped after $index match file(s): $bundle"
}
