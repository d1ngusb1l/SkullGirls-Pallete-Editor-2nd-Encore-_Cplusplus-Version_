# Read-only resource evidence sampler. Never writes game memory and never enables a trigger.
# Allowlisted characters and candidate operands come from the offline FOIT inventory
# (scripts/investigate-foit-resources.py); they are candidates, not established resources.
#
#   powershell -File scripts/read-character-resources.ps1 -Character Valentine -Seconds 30
#
# Per changed sample it records the match root, every fighter of the chosen character
# (slot, actor, palette number) and every entity in the six-slot fighter-entity table
# owned by that actor (entity+0x330 == actor). For each owned entity: current and previous
# animation, the flag words read by operand kind 0x20 (native 0x48BF30 tests bit n at
# entity+0x2C4+4*(n/32); four words, bits 0-127), the candidate ordinary variables, and each context pointer
# (+0x2D4 +0x2D8 +0x2DC +0x2E0 +0x2E4, see native 0x48BEC0) classified against the
# known actors and entities, with that context's candidate variables when allowlisted.
# Helpers and projectiles outside the six-slot table are not enumerated: no list of
# them is established. Raw output, including process pointers, belongs in ignored build/.
#
# -Scan reads every own variable 0x34-0xB0 (the block between the special-cased IDs
# 0x2F-0x33 and the flag words at +0x2C4) instead of the candidate list. Use it when the
# archive gives no lead; keep runs short, since frame timers make most samples change.
#
# Umbrella (Hunger research): Hunger looks helper-owned (Hungern), and the variable that
# holds it is not known. Her entry therefore scans a block of kind-1 variables on her
# own entity and on every non-null context pointer, and records each context's
# animation and flag words so a Hungern helper reached through a context shows up.
# It also records the native overlay records of her current palette (texture name,
# bands, lighting, tint and the unexplained bytes +84..+95), because the game's own
# Hungern shaders appear to live there and a palette-applied overlay replaces them.
param(
    [Parameter(Mandatory=$true)][ValidateSet('Squigly','BlackDahlia','Valentine','Beowulf','Annie','Painwheel','MsFortune','RoboFortune','BigBand','Cerebella','Peacock','Parasoul','Eliza','Umbrella')][string]$Character,
    [ValidateRange(0,120)][int]$Seconds=0,
    [switch]$Scan,
    [string]$OutputPath='',
    [string]$GamePath=''
)
$ErrorActionPreference='Stop'
if(!$OutputPath){$OutputPath="build/resource-samples/$($Character.ToLower())-$([DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')).json"}

# Candidate operands per character. Self = ordinary kind-1 variables on the entity.
# Context = variables read through a context pointer, keyed by the pointer field.
$candidates=@{
    Beowulf     =@{self=@(0x64);context=@{}}                                   # control: validated Hype
    Squigly     =@{self=@(0x63,0x64,0x65);context=@{}}                          # stance progress/cap; flags 15,16
    BlackDahlia =@{self=@(0x63,0x92,0x98,0xA8,0xB0,0x3F,0x9F);context=@{}}  # ammo word; gunshots write 0x63 mod 10 to 0x98/0xA8/0xB0
    Valentine   =@{self=@(0x63);context=@{'0x2E4'=@(0x63)}}                       # flags 23,24,25; [e+0x2E4]:0x63
    Annie       =@{self=@(0x63);context=@{}}                                   # Star Power: flag 25 for the install, 0x63 timer (100 down to 0)
    Painwheel   =@{self=@();context=@{}}                                        # Hatred Install: flag 25 (flag 24 never set), 0x8F = 64
    MsFortune   =@{self=@();context=@{}}                                        # headless: no lead, use -Scan
    RoboFortune =@{self=@();context=@{}}                                        # head drone count: c.HK_Until3Heads, use -Scan; Lvl 3 Det Mode: flag 29 (flag 30 = detonation tick)
    # Lingering taunt effects: flag words are always recorded; add -Scan for variables.
    # Leads per character come from scripts/find-taunt-leads.py.
    BigBand     =@{self=@();context=@{}}                                        # Lvl 1 Blockbuster extra hits; Taunt_End sets flags 25/68
    Cerebella   =@{self=@();context=@{}}                                        # next Lock n' Load cat chance
    Peacock     =@{self=@();context=@{}}                                        # next full Shadow of Impending Doom drops Tenrai Ha
    Eliza       =@{self=@();context=@{}}                                        # Sekhmet boost; Lady of Slaughter heal
    Umbrella    =@{self=@(0x30..0xBF);context=@{'0x2D4'=@(0x30..0xBF);'0x2D8'=@(0x30..0xBF);'0x2DC'=@(0x30..0xBF);'0x2E0'=@(0x30..0xBF);'0x2E4'=@(0x30..0xBF)};contextState=$true;overlays=$true;omitZero=$true} # Hunger: unknown variable, scanned
    # Tears: own 0x63 = running toss counter, 0x64 = slot ring 0-6 (live capture); 0x8E pulse; tear helpers
    # reached through context pointers flip 0xFD/0xFE 0->1->0 when Napalm Pillar detonates them.
    Parasoul    =@{self=@(0x63,0x64,0x8E);context=@{'0x2D4'=@(0xFD,0xFE);'0x2D8'=@(0xFD,0xFE);'0x2DC'=@(0xFD,0xFE);'0x2E0'=@(0xFD,0xFE);'0x2E4'=@(0xFD,0xFE)}}
}
$selected=$candidates[$Character]
if($Scan){$selected=@{self=@(0x34..0xB0);context=$selected.context}}   # BlackDahlia empower, Beowulf chair: use -Scan
$contextFields=@(0x2D4,0x2D8,0x2DC,0x2E0,0x2E4)

if(!('CharacterResourceReader' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class CharacterResourceReader {
 [DllImport("kernel32.dll",SetLastError=true)] public static extern IntPtr OpenProcess(uint access,bool inherit,int id);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool ReadProcessMemory(IntPtr process,IntPtr address,byte[] data,UIntPtr size,out UIntPtr read);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
}
'@
}
. "$PSScriptRoot/GameProcess.ps1"
$game=Select-GameProcess $GamePath;$moduleBase=$game.MainModule.BaseAddress.ToInt64()
# 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
$processHandle=[CharacterResourceReader]::OpenProcess(0x410,$false,$game.Id)
if($processHandle -eq [IntPtr]::Zero){throw 'Could not open runner read-only.'}
function Read-Bytes([long]$Address,[int]$Count) {
    if($Address -le 0 -or $Address -gt [long][uint32]::MaxValue -or $Count -lt 1 -or $Count -gt 4096){throw 'Read exceeds diagnostic bounds.'}
    $bytes=[byte[]]::new($Count);$read=[UIntPtr]::Zero
    if(![CharacterResourceReader]::ReadProcessMemory($processHandle,[IntPtr]$Address,$bytes,[UIntPtr]::new([uint64]$Count),[ref]$read) -or $read.ToUInt64() -ne $Count){throw 'Read-only probe failed.'}
    return ,$bytes
}
function Try-Bytes([long]$Address,[int]$Count){try{return ,(Read-Bytes $Address $Count)}catch{return $null}}
function U32([long]$Address){[BitConverter]::ToUInt32((Read-Bytes $Address 4),0)}
function Hex([long]$Value){'{0:X8}' -f $Value}
function Float-Value([float]$Value){if([float]::IsNaN($Value) -or [float]::IsInfinity($Value)){return "non-finite"};return $Value}
function Read-Variables([long]$Entity,[int[]]$Ids) {
    $values=[ordered]@{}
    if($Ids.Count -gt 8) {
        # Contiguous blocks (-Scan, Umbrella) are read in one call. Umbrella's six blocks leave
        # zero values out to keep traces small (omitZero); -Scan keeps every value.
        $first=($Ids|Measure-Object -Minimum).Minimum;$last=($Ids|Measure-Object -Maximum).Maximum
        $block=Try-Bytes ($Entity+4*$first) (4*($last-$first+1))
        if(!$block -and $selected.omitZero){$values.unreadable=$true;return $values}
        foreach($id in $Ids) {
            if(!$block){$values[('0x{0:x2}' -f $id)]='unreadable';continue}
            $value=[BitConverter]::ToSingle($block,4*($id-$first))
            if($value -ne 0 -or !$selected.omitZero){$values[('0x{0:x2}' -f $id)]=Float-Value $value}
        }
        return $values
    }
    foreach($id in $Ids) {
        $bytes=Try-Bytes ($Entity+4*$id) 4
        $values[('0x{0:x2}' -f $id)]=$(if($bytes){Float-Value ([BitConverter]::ToSingle($bytes,0))}else{'unreadable'})
    }
    return $values
}
# Native overlay records of one palette number: vector header at [palette+0x14]+12*index,
# 120-byte records with an inline name (+4, length +20, capacity +24) and a band vector
# at +32/+36. Read-only; bytes +84..+95 are recorded raw because their meaning is open.
function Read-Overlays([long]$Actor,[int]$Index) {
    $palette=[long](U32 ($Actor+0x328));$outer=[long](U32 ($palette+0x14))
    if(!$palette -or !$outer){return @()}
    $begin=[long](U32 ($outer+12*$Index));$end=[long](U32 ($outer+12*$Index+4))
    if($end -lt $begin -or ($end-$begin) % 120 -or ($end-$begin) -gt 120*16){return @{invalid=$true}}
    $records=@()
    for($a=$begin;$a -lt $end;$a+=120) {
        $r=Read-Bytes $a 120;$length=[BitConverter]::ToUInt32($r,20);$capacity=[BitConverter]::ToUInt32($r,24)
        $name=$(if($length -le 15 -and $capacity -eq 15){[Text.Encoding]::ASCII.GetString($r,4,$length)}else{'(heap name)'})
        $bandBegin=[long][BitConverter]::ToUInt32($r,32);$bandEnd=[long][BitConverter]::ToUInt32($r,36);$bands=@()
        if($bandBegin -and $bandEnd -gt $bandBegin -and $bandEnd-$bandBegin -le 255){$bands=@((Read-Bytes $bandBegin ([int]($bandEnd-$bandBegin)))|ForEach-Object {[int]$_})}
        $records+=[ordered]@{texture=$name;bands=$bands;lighting=[int]$r[44];tint=[BitConverter]::ToUInt32($r,48)
            head=([BitConverter]::ToString($r,0,4));tail=([BitConverter]::ToString($r,84,12))}
    }
    return ,$records
}

$observations=[Collections.Generic.List[object]]::new();$reason='Completed';$initialRoot=0
try {
    $pe=U32 ($moduleBase+0x3c)
    if($pe -gt 0x10000 -or (U32 ($moduleBase+$pe+8)) -ne 0x6af3723f -or (U32 ($moduleBase+$pe+24+56)) -ne 0x8bd000){throw 'Unsupported game build; no samples taken.'}
    $initialRoot=U32 ($moduleBase+0x85ea4c)
    if(!$initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){throw 'An active match is required.'}
    $watch=[Diagnostics.Stopwatch]::StartNew();$previous=''
    do {
        if((U32 ($moduleBase+0x85ea4c)) -ne $initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){$reason='Match changed; stopped before using stale pointers';break}
        $actors=@{};$entitySlots=@{}
        for($n=0;$n -lt 6;++$n) {
            $a=U32 ($initialRoot+0x5e8+4*$n);if($a){$actors[[long]$a]=$n}
            $e=U32 ($initialRoot+0x1d4+4*$n);if($e){$entitySlots[[long]$e]=$n}
        }
        function Classify([long]$Pointer,[long]$Self) {
            if(!$Pointer){return 'null'}
            if($Pointer -eq $Self){return 'self'}
            if($entitySlots.ContainsKey($Pointer)) {
                $ownerBytes=Try-Bytes ($Pointer+0x330) 4;$owner=$(if($ownerBytes){[long][BitConverter]::ToUInt32($ownerBytes,0)}else{0})
                return "entity-slot-$($entitySlots[$Pointer]) owner=$(if($actors.ContainsKey($owner)){'actor-slot-'+$actors[$owner]}else{'unknown'})"
            }
            if($actors.ContainsKey($Pointer)){return "actor-slot-$($actors[$Pointer])"}
            $ownerBytes=Try-Bytes ($Pointer+0x330) 4
            if($ownerBytes) {
                $owner=[long][BitConverter]::ToUInt32($ownerBytes,0)
                if($actors.ContainsKey($owner)){return "other owner=actor-slot-$($actors[$owner])"}
            }
            return 'other'
        }
        $fighters=@()
        for($slot=0;$slot -lt 6;++$slot) {
            $actor=[long](U32 ($initialRoot+0x5e8+4*$slot));if(!$actor){continue}
            $name=[Text.Encoding]::ASCII.GetString((Read-Bytes ($actor+0x310) 32)).Split([char]0)[0]
            if($name -ne $Character){continue}
            $row=[ordered]@{slot=$slot;team=$(if($slot -lt 3){1}else{2});actor=(Hex $actor);paletteIndex=[int](Read-Bytes ($actor+0x330) 1)[0];entities=@()}
            foreach($entity in @($entitySlots.Keys | Sort-Object)) {
                if((U32 ($entity+0x330)) -ne $actor){continue}
                $motion=Read-Bytes ($entity+0x9c) 8;$flags=Read-Bytes ($entity+0x2c4) 16
                $item=[ordered]@{entitySlot=$entitySlots[$entity];entity=(Hex $entity)
                    animation=(Float-Value ([BitConverter]::ToSingle($motion,0)));previous=(Float-Value ([BitConverter]::ToSingle($motion,4)))
                    flags=@(0,4,8,12 | ForEach-Object {Hex ([BitConverter]::ToUInt32($flags,$_))})
                    variables=(Read-Variables $entity $selected.self);contexts=[ordered]@{}}
                foreach($field in $contextFields) {
                    $pointer=[long](U32 ($entity+$field))
                    $context=[ordered]@{pointer=(Hex $pointer);class=(Classify $pointer $entity)}
                    $key='0x{0:X3}' -f $field
                    if($selected.context.ContainsKey($key) -and $pointer -and !($selected.contextState -and $context.class -eq 'self')){$context.variables=Read-Variables $pointer $selected.context[$key]}
                    if($selected.contextState -and $pointer -and $context.class -ne 'self') {
                        $cm=Try-Bytes ($pointer+0x9c) 8;$cf=Try-Bytes ($pointer+0x2c4) 16
                        if($cm){$context.animation=Float-Value ([BitConverter]::ToSingle($cm,0))}
                        if($cf){$context.flags=@(0,4,8,12 | ForEach-Object {Hex ([BitConverter]::ToUInt32($cf,$_))})}
                    }
                    $item.contexts[$key]=$context
                }
                if((U32 ($entity+0x330)) -ne $actor -or (U32 ($initialRoot+0x5e8+4*$slot)) -ne $actor){throw 'Actor ownership changed during sample.'}
                $row.entities+=$item
            }
            $row.ownedEntityCount=$row.entities.Count
            if($selected.overlays){$row.overlays=Read-Overlays $actor $row.paletteIndex}
            $fighters+=$row
        }
        if((U32 ($moduleBase+0x85ea4c)) -ne $initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){$reason='Match changed during sample; discarded sample';break}
        $signature=ConvertTo-Json -InputObject $fighters -Depth 8 -Compress
        if($signature -ne $previous) {
            $sample=[ordered]@{utc=[DateTime]::UtcNow.ToString('o');elapsedMs=$watch.ElapsedMilliseconds;fighters=$fighters}
            $observations.Add($sample);$sample | ConvertTo-Json -Depth 10 -Compress | Write-Output;$previous=$signature
        }
        if(!$Seconds){break};Start-Sleep -Milliseconds 10
    } while($watch.Elapsed.TotalSeconds -lt $Seconds)
} catch {
    $reason=$_.Exception.Message;throw
} finally {
    [void][CharacterResourceReader]::CloseHandle($processHandle)
    $directory=Split-Path -Parent $OutputPath;if($directory){New-Item -ItemType Directory -Force $directory | Out-Null}
    $report=[ordered]@{gameBuild=26588330;pid=$game.Id;root=(Hex $initialRoot);character=$Character;readOnly=$true
        scan=[bool]$Scan;candidates=$selected;runtimeTriggerSupport='Not queried; evidence only';endReason=$reason;observations=$observations.ToArray()}
    $report | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $OutputPath -Encoding utf8
}
