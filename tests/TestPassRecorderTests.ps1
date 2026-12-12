# Offline checks for scripts/test-pass: the recorder core against a simulated game process,
# and the test palette writer. No game needed (runs in Windows PowerShell 5.1 or pwsh 7).
#   powershell -ExecutionPolicy Bypass -File tests/TestPassRecorderTests.ps1 [-PalOut DIR]
# -PalOut writes the generated .pal files so tests/TestPassPalDecode.cpp can decode them
# with the editor's own codec.
param([string]$PalOut='')
$ErrorActionPreference='Stop'
$scripts=Join-Path $PSScriptRoot '../scripts/test-pass'
. "$scripts/TestPassPal.ps1"
if(!('TestPassRecorder' -as [type])){Add-Type -Path "$scripts/TestPassRecorder.cs"}
if(!('SimulatedGame' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
public class SimulatedGame {
    public SortedDictionary<long,byte[]> Blocks=new SortedDictionary<long,byte[]>();
    public long Now; public HashSet<int> Keys=new HashSet<int>();
    public List<KeyValuePair<long,int>> KeyScript=new List<KeyValuePair<long,int>>(); // press at ms
    public List<KeyValuePair<long,Action<SimulatedGame>>> Events=new List<KeyValuePair<long,Action<SimulatedGame>>>();
    public void Add(long address,int size){Blocks[address]=new byte[size];}
    public void W32(long address,uint value){var b=Find(address,4);var bytes=BitConverter.GetBytes(value);Array.Copy(bytes,0,b.Value,address-b.Key,4);}
    public void Bytes(long address,byte[] data){var b=Find(address,data.Length);Array.Copy(data,0,b.Value,address-b.Key,data.Length);}
    KeyValuePair<long,byte[]> Find(long address,int count){
        foreach(var b in Blocks) if(address>=b.Key && address+count<=b.Key+b.Value.Length) return b;
        throw new Exception("unmapped "+address.ToString("X"));
    }
    public byte[] Read(long address,int count){
        foreach(var b in Blocks) if(address>=b.Key && address+count<=b.Key+b.Value.Length){var r=new byte[count];Array.Copy(b.Value,address-b.Key,r,0,count);return r;}
        return null;
    }
    public bool KeyDown(int key){
        foreach(var k in KeyScript) if(k.Value==key && Now>=k.Key && Now<k.Key+40) return true;
        return false;
    }
    public void Advance(int ms){
        Now+=ms;
        for(int i=Events.Count-1;i>=0;--i) if(Events[i].Key<=Now){var a=Events[i].Value;Events.RemoveAt(i);a(this);}
    }
}
'@
}
$failures=0
function Check([bool]$Condition,[string]$Message){if(!$Condition){Write-Host "FAIL: $Message" -ForegroundColor Red;$script:failures++}}

# ---- simulated game build 26588330 -------------------------------------------------------
$base=0x400000;$g=New-Object SimulatedGame
$g.Add($base,0x1000);$g.W32($base+0x3c,0x100);$g.W32($base+0x108,0x6af3723f);$g.W32($base+0x100+24+56,0x8bd000)
$g.Add($base+0x85e000,0x1000)
$root=0x1000000;$g.Add($root,0x2000);$g.W32($base+0x85ea4c,$root);$g.W32($root+0x168,4)
$names=@('Annie','Beowulf')
$sizes=@(1,4,3,0,5,2,3,2,2,1,4)   # band 0 transparent, an empty band 3, 27 colors
$count=($sizes|Measure-Object -Sum).Sum
for($slot=0;$slot -lt 2;++$slot) {
    $actor=0x2000000+0x100000*$slot;$entity=0x3000000+0x100000*$slot;$pal=0x4000000+0x100000*$slot
    $g.Add($actor,0x1000);$g.Add($entity,0x1000);$g.Add($pal,0x1000)
    $g.W32($root+0x5e8+4*$slot,$actor);$g.W32($root+0x1d4+4*$slot,$entity);$g.W32($entity+0x330,$actor)
    $g.Bytes($actor+0x310,[Text.Encoding]::ASCII.GetBytes($names[$slot]+"`0"))
    $g.Bytes($actor+0x330,[byte[]]@($slot));$g.W32($actor+0x328,$pal)
    $g.W32($pal,20);$g.W32($pal+4,$count)
    $g.W32($pal+8,$pal+0x100);$g.W32($pal+0x100+4*$slot,$pal+0x400)               # color table -> colors
    for($i=0;$i -lt $count;++$i){$g.W32($pal+0x400+4*$i,$(if($i){[uint32](0xFF102030L+$i)}else{[uint32]0}))}
    $g.W32($pal+0x38,$pal+0x200);$g.W32($pal+0x200+4*$slot,0xFF000000L)              # line
    $g.W32($pal+0xc,$pal+0x280);$g.W32($pal+0x280+4*$slot,$pal+0x300);$g.W32($pal+0x300,0x80FF0000L);$g.W32($pal+0x304,0x800000FFL)
    $g.W32($pal+0x5c,$pal+0x800);$g.W32($pal+0x60,$pal+0x800+4*$sizes.Count)
    for($b=0;$b -lt $sizes.Count;++$b){$g.Bytes($pal+0x800+4*$b,[byte[]]@($sizes[$b]))}
    $g.W32($pal+0x14,0)
    $g.W32($entity+0x2d4,$entity)                                                   # self context
}
# A helper reached through entity0+0x2D8 appears at 300 ms; entity0 flag bit 14 is set at 500 ms.
$helper=0x5000000;$g.Add($helper,0x400)
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 300,([Action[SimulatedGame]]{param($s)$s.W32(0x3000000+0x2d8,0x5000000)})))
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 500,([Action[SimulatedGame]]{param($s)$s.W32(0x3000000+0x2c4,0x4000);$s.W32(0x5000000+0x9c,0x42000000)})))
$g.KeyScript.Add((New-Object 'Collections.Generic.KeyValuePair[long,int]' 200,0x78))   # F9 marker
$g.KeyScript.Add((New-Object 'Collections.Generic.KeyValuePair[long,int]' 600,0x79))   # F10 pass
$g.KeyScript.Add((New-Object 'Collections.Generic.KeyValuePair[long,int]' 900,0x77))   # F8 next

$r=New-Object TestPassRecorder
$r.ModuleBase=$base;$r.IntervalMs=33
$r.ReadMemory=[Func[long,int,byte[]]]{param($a,$n)$g.Read($a,$n)}
$r.KeyDown=[Func[int,bool]]{param($k)$g.KeyDown($k)}
$r.Clock=[Func[long]]{$g.Now}
$r.Sleep=[Action[int]]{param($ms)$g.Advance($ms)}
Check $r.SupportedBuild() 'Simulated build was not recognized.'

$temp=Join-Path ([IO.Path]::GetTempPath()) ("test-pass-"+[Guid]::NewGuid().ToString('N'))
$file=Join-Path $temp 'step.jsonl.gz'
$outcome=$r.RunStep($file,'{"id":"T1"}',60)
Check ($outcome -eq 'next') "Expected F8 to end the step, got $outcome."
$reader=New-Object IO.StreamReader((New-Object IO.Compression.GZipStream([IO.File]::OpenRead($file),[IO.Compression.CompressionMode]::Decompress)))
$lines=@();while(($l=$reader.ReadLine()) -ne $null){$lines+=($l|ConvertFrom-Json)};$reader.Close()
$meta=$lines[0]
Check ($meta.type -eq 'meta' -and $meta.step.id -eq 'T1' -and $meta.fighters[1].character -eq 'Beowulf') 'Meta header is wrong.'
Check (@($meta.palettes).Count -eq 2 -and (@($meta.palettes[0].groupSizes) -join ',') -eq '1,4,3,0,5,2,3,2,2,1,4' -and @($meta.palettes[1].colors).Count -eq $count) 'Palette snapshot is wrong.'
Check ($meta.palettes[1].paletteIndex -eq 1 -and $meta.palettes[0].superShadowColors[1] -eq 0x800000FFL) 'Palette index or shadow colors are wrong.'
Check (@($lines | Where-Object {$_.type -eq 'marker'}).Count -eq 1) 'F9 marker missing.'
Check (@($lines | Where-Object {$_.type -eq 'verdict' -and $_.verdict -eq 'pass'}).Count -eq 1) 'F10 verdict missing.'
$region=@($lines | Where-Object {$_.type -eq 'region'})
Check ($region.Count -eq 1 -and $region[0].name -eq 'obj05000000' -and $region[0].owner -eq 'entity0' -and $region[0].field -eq '0x2D8') 'Context helper region missing.'
$ticks=@($lines | Where-Object {$_.type -eq 'tick'})
$flagTick=@($ticks | Where-Object {$_.changes.PSObject.Properties.Name -contains 'entity0:2C4'})
Check ($flagTick.Count -eq 2 -and $flagTick[1].changes.'entity0:2C4' -eq '00004000') 'Flag change not recorded as a delta.'
Check (@($ticks | Where-Object {$_.changes.PSObject.Properties.Name -contains 'obj05000000:9C'}).Count -ge 1) 'Helper region not sampled.'
Check ($lines[-1].type -eq 'end' -and $lines[-1].reason -eq 'next') 'End line missing.'

# Match change ends a part; no match = waiting, F8 skips.
$g.Now=0;$g.KeyScript.Clear()
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 200,([Action[SimulatedGame]]{param($s)$s.W32(0x1000000+0x168,2)})))
$outcome=$r.RunStep((Join-Path $temp 'part.jsonl.gz'),'{"id":"T2"}',60)
Check ($outcome -eq 'match-ended') "Expected match-ended, got $outcome."
$g.Now=0;$g.KeyScript.Add((New-Object 'Collections.Generic.KeyValuePair[long,int]' 300,0x77))
$outcome=$r.RunStep((Join-Path $temp 'none.jsonl.gz'),'{"id":"T3"}',60)
Check ($outcome -eq 'next' -and !(Test-Path (Join-Path $temp 'none.jsonl.gz'))) 'Waiting for a match should skip on F8 without a file.'
$g.W32($root+0x168,4)

# Overlay tracking: header and records become regions; a moved header keeps the old records.
$ovPal=0x4000000;$outer=0x6000000;$recA=0x6100000;$recB=0x6200000
$g.Add($outer,0x40);$g.Add($recA,240);$g.Add($recB,120)
$g.W32($ovPal+0x14,$outer);$g.W32($outer,$recA);$g.W32($outer+4,$recA+240)
$g.Now=0;$g.KeyScript.Clear()
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 200,([Action[SimulatedGame]]{param($s)$s.W32(0x6000000,0x6200000);$s.W32(0x6000004,0x6200000+120)})))
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 300,([Action[SimulatedGame]]{param($s)$s.W32(0x6100000,0x01010000)})))
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 400,([Action[SimulatedGame]]{param($s)$s.W32(0x1000000+0x168,2)})))
$r.TrackOverlays=$true
$outcome=$r.RunStep((Join-Path $temp 'overlay.jsonl.gz'),'{"id":"T5"}',60)
$r.TrackOverlays=$false;$g.W32($root+0x168,4);$g.W32($ovPal+0x14,0)
$reader=New-Object IO.StreamReader((New-Object IO.Compression.GZipStream([IO.File]::OpenRead((Join-Path $temp 'overlay.jsonl.gz')),[IO.Compression.CompressionMode]::Decompress)))
$ov=@();while(($l=$reader.ReadLine()) -ne $null){$ov+=($l|ConvertFrom-Json)};$reader.Close()
$ovRegions=@($ov | Where-Object {$_.type -eq 'region' -and $_.field -like 'overlay-*'} | ForEach-Object {$_.name})
Check (($ovRegions -join ',') -eq 'ovh0@06000000,ovr06100000,ovr06100078,ovr06200000') "Overlay regions are wrong: $($ovRegions -join ',')"
Check (@($ov | Where-Object {$_.type -eq 'tick' -and $_.changes.PSObject.Properties.Name -contains 'ovr06100000:0' -and $_.changes.'ovr06100000:0' -eq '01010000'}).Count -eq 1) 'Old overlay record stopped being tracked after the header moved.'

# Chat control: commands from a file act like keys and the file is consumed.
$control=Join-Path $temp 'command.txt';$r.ControlPath=$control
$g.Now=0;$g.KeyScript.Clear()
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 100,([Action[SimulatedGame]]{param($s)[IO.File]::WriteAllText($control,"fail`nmarker")}.GetNewClosure())))
$g.Events.Add((New-Object 'Collections.Generic.KeyValuePair[long,Action[SimulatedGame]]' 300,([Action[SimulatedGame]]{param($s)[IO.File]::WriteAllText($control,"next")}.GetNewClosure())))
$outcome=$r.RunStep((Join-Path $temp 'chat.jsonl.gz'),'{"id":"T4"}',60)
Check ($outcome -eq 'next' -and !(Test-Path $control)) "Control file next was not honored ($outcome)."
$reader=New-Object IO.StreamReader((New-Object IO.Compression.GZipStream([IO.File]::OpenRead((Join-Path $temp 'chat.jsonl.gz')),[IO.Compression.CompressionMode]::Decompress)))
$chat=$reader.ReadToEnd();$reader.Close()
Check ($chat.Contains('"verdict":"fail"') -and $chat.Contains('"type":"marker"')) 'Control file verdict or marker missing.'
$r.ControlPath=$null

# ---- test palettes ------------------------------------------------------------------------
$plan=Get-Content -Raw -LiteralPath "$scripts/test-pass-plan.json" | ConvertFrom-Json
$snapshot=@(($r.SnapshotPalettes() | ConvertFrom-Json) | ForEach-Object {$_})
if($PalOut){New-Item -ItemType Directory -Force $PalOut | Out-Null}
# A recipe for any character ("*") gets a 16-group palette, like a real fighter's.
$wide=$snapshot[0].PSObject.Copy();$wide.character='Painwheel';$wide.groupSizes=@(1)+@(2)*15
$wide.colors=@([uint32]0)+@(1..30 | ForEach-Object {[uint32](0xFF000000L+$_)})
foreach($recipeName in $plan.recipes.PSObject.Properties.Name) {
    $recipe=$plan.recipes.$recipeName
    if($recipe.character -eq '*'){$palette=$wide.PSObject.Copy()}else{$palette=$snapshot[0].PSObject.Copy();$palette.character=$recipe.character}
    $groups=[int[]]@($palette.groupSizes);$n=@($palette.colors).Count
    $pal=New-TestPal $palette $recipe $null
    $json=$pal.Json | ConvertFrom-Json
    Check ($pal.Bytes.Count -eq 22+4*($n-1)+12+12+[Text.Encoding]::UTF8.GetByteCount($pal.Json)) "$recipeName has a wrong file length."
    Check ([Text.Encoding]::ASCII.GetString($pal.Bytes,0,$palette.character.Length) -eq $palette.character) "$recipeName prefix name is wrong."
    $used=@{}
    foreach($rule in @($json.effects.transformations)) {
        $marker=$pal.Markers[$rule.id]
        Check ($marker -ge 1 -and $groups[$marker] -gt 0) "$recipeName marker group is empty."
        Check (@($rule.links | Where-Object {$_[1] -ne $marker -or $groups[$_[0]] -eq 0 -or $_[0] -eq $marker}).Count -eq 0) "$recipeName links are wrong."
        if($rule.predicate.provider -eq 'battle-stat'){foreach($l in @($rule.links)){Check (!$used.ContainsKey([int]$l[0])) "$recipeName stat rules share group $($l[0]).";$used[[int]$l[0]]=1}}
    }
    if($recipeName -eq 'battle-stats'){Check ($pal.Version -eq 10 -and @($json.effects.transformations).Count -eq 5) 'Battle stat recipe should be five schema 10 rules.'}
    if($PalOut){[IO.File]::WriteAllBytes((Join-Path $PalOut "$recipeName.pal"),$pal.Bytes)}
}
$neutral=New-TestPal $snapshot[1] $null $null
Check ($neutral.Version -eq 3 -and ($neutral.Json | ConvertFrom-Json).effects.transformations.Count -eq 0) 'Neutral palette is not a plain V3 file.'
if($PalOut){[IO.File]::WriteAllBytes((Join-Path $PalOut 'neutral.pal'),$neutral.Bytes)}
$toggle=New-TestPal ($snapshot[0].PSObject.Copy() | ForEach-Object {$_.character='Beowulf';$_}) $plan.recipes.'beowulf-toggle' $null
Check ($toggle.Version -eq 9) 'Toggle recipe should be schema 9.'
$even=@(($toggle.Json|ConvertFrom-Json).effects.transformations[0].links | ForEach-Object {$_[0]})
Check (@($even | Where-Object {$_ % 2}).Count -eq 0 -and $even.Count -gt 0) 'Even-group split is wrong.'
Check ((New-TestPal ($snapshot[0].PSObject.Copy() | ForEach-Object {$_.character='Annie';$_}) $plan.recipes.'annie-star-power' $null).Version -eq 8) 'Install recipe should be schema 8.'

# Step palette files: written on change only, rewritten on reapply, native colors cached.
$auto=Join-Path $temp 'autoload';$out=Join-Path $temp 'bundle';New-Item -ItemType Directory -Force $auto,$out | Out-Null
$sessionB=$plan.sessions | Where-Object {$_.id -eq 'B'}
$step=@{};foreach($s in $sessionB.steps){$step[$s.id]=$s}
$json=$r.SnapshotPalettes()
$first=@(Update-TestPassPalettes $plan $sessionB $step['B1-hype-levels'] $json $auto $out)
Check ($first.Count -eq 2) "Expected Annie (neutral) and Beowulf files, got $($first.Count)."
Check (($first | Where-Object {$_.character -eq 'Beowulf'}).recipe -eq 'beowulf-hype-levels' -and ($first | Where-Object {$_.character -eq 'Annie'}).recipe -eq $null) 'Wrong recipes chosen for B1.'
Check ((Test-Path (Join-Path $auto 'Beowulf-p1.pal')) -and (Test-Path (Join-Path $auto 'native-Beowulf-p1.json')) -and (Test-Path (Join-Path $out 'B1-hype-levels-Beowulf-p1.pal'))) 'Palette or native cache file missing.'
$again=@(Update-TestPassPalettes $plan $sessionB $step['B1-hype-levels'] $json $auto $out)
Check ($again.Count -eq 0) 'Unchanged palette files were rewritten.'
$toggle=@(Update-TestPassPalettes $plan $sessionB $step['B3-toggle'] $json $auto $out)
Check ($toggle.Count -eq 1 -and $toggle[0].version -eq 9) 'Step override did not switch the Beowulf file.'
$reload=@(Update-TestPassPalettes $plan $sessionB $step['B4-toggle-reload'] $json $auto $out)
Check ($reload.Count -eq 1 -and $reload[0].character -eq 'Beowulf') 'Reapply did not rewrite the file.'
# A live palette that already carries test colors still starts from the cached native colors.
$live=(($json | ConvertFrom-Json) | ForEach-Object {$_});$live[1].colors[$count-1]=123
$fromNative=(New-TestPal $live[1] $plan.recipes.'beowulf-toggle' ([uint32[]]@(([IO.File]::ReadAllText((Join-Path $auto 'native-Beowulf-p1.json')) | ConvertFrom-Json) | ForEach-Object {$_})))
Check ([Convert]::ToBase64String($fromNative.Bytes) -eq [Convert]::ToBase64String([IO.File]::ReadAllBytes((Join-Path $auto 'Beowulf-p1.pal')))) 'Native colors were not used.'

# Plan consistency: every recipe exists and belongs to the character it is assigned to.
foreach($s in $plan.sessions) {
    $assignments=@($s.pals.PSObject.Properties) + @($s.steps | ForEach-Object {if($_.pals){$_.pals.PSObject.Properties}})
    foreach($a in $assignments){if($a.Value){Check ($plan.recipes.($a.Value).character -eq $a.Name) "Recipe $($a.Value) assigned to $($a.Name)."}}
    foreach($step in $s.steps){Check ($step.id -and $step.say -and @($step.do).Count -gt 0) "Step $($step.id) is incomplete."}
}
foreach($t in $plan.training.PSObject.Properties){foreach($id in @($t.Value | Where-Object {$_})){$c=$plan.recipes.$id.character;Check ($c -eq $t.Name -or $c -eq '*') "Training recipe $id does not fit $($t.Name)."}}
$ids=@($plan.sessions | ForEach-Object {$_.steps} | ForEach-Object {$_.id})
Check (($ids | Sort-Object -Unique).Count -eq $ids.Count) 'Step ids are not unique.'

if($env:TEST_PASS_KEEP){Write-Host "Kept $temp"}else{Remove-Item -Recurse -Force $temp}
if($failures){Write-Host "$failures check(s) failed." -ForegroundColor Red;exit 1}
Write-Host 'TestPassRecorderTests passed.' -ForegroundColor Green
