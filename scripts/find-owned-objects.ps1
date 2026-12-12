# Read-only scan for game objects owned by one fighter, to find helpers and projectiles
# (for example Parasoul's tears) that live outside the six-slot fighter-entity table.
# Never writes game memory and never enables a trigger.
#
#   powershell -File scripts/find-owned-objects.ps1 -Character Parasoul -Seconds 60
#
# Each sample walks the game's committed read/write memory and keeps every 4-byte-aligned
# object base B where dword[B] lies inside the game image (a vtable pointer) and
# dword[B+0x330] equals the fighter's actor (the owner field the fighter entities use).
# Objects are grouped by vtable; for each group the sample records the count and, per
# object, its address and current/previous animation (floats at +0x9C/+0xA0, as on fighter
# entities). A group whose count follows the tears on screen is the tear helper class.
# -OwnerOffset 0x2D4 -OwnerIsEntity matches the script context the FOIT inventory shows
# spawned helpers using for their owner: Parasoul's tear tables write the owner's
# variables through [e+0x2D4], so a live tear holds her fighter entity (not her actor)
# there. Each of the fighter's six-slot entities is then searched as the owner value.
# -Variables 0x7C,0x86 adds those kind-1 variables per object (for tears: spawn serial + 2
# and ring slot, written by the tear's StartState).
#
#   powershell -File scripts/find-owned-objects.ps1 -Character Parasoul -Seconds 120 -AnyHeader -OwnerOffset 0x2D4 -OwnerIsEntity -Variables 0x7C,0x86
#
# -References (with -OwnerIsEntity) looks for the game's list of live objects: it takes
# the fighter's entities plus every found object in the same allocation as her entity
# (live tears; frozen snapshot copies elsewhere are left out) and reports every dword in
# committed read/write memory that points at one of them, with the 16 dwords around it
# and which of those also point at a target or a six-slot entity. A run of such pointers
# that gains and loses tears as they spawn and retire is the live list.
# -AnyHeader drops the vtable test (pooled helpers can start with a zero dword) and keeps
# objects whose +0x9C animation is a whole number 0-4095; groups are then keyed by the
# allocation region, and each group reports the smallest spacing between its objects.
# One sample walks all committed memory (about 1.5 s), so -IntervalMs below that has no effect.
# Raw output, including process pointers, belongs in ignored build/.
param(
    [Parameter(Mandatory=$true)][ValidateSet('Parasoul','Peacock','Eliza','Fukua','Umbrella','RoboFortune','Annie')][string]$Character,
    [ValidateRange(0,120)][int]$Seconds=0,
    [ValidateRange(100,5000)][int]$IntervalMs=250,
    [switch]$AnyHeader,
    [ValidateSet(0x2D4,0x2D8,0x2DC,0x2E0,0x2E4,0x330)][int]$OwnerOffset=0x330,
    [switch]$OwnerIsEntity,
    [string[]]$Variables=@(),
    [switch]$References,
    [string]$OutputPath='',
    [string]$GamePath=''
)
$ErrorActionPreference='Stop'
if(!$OutputPath){$OutputPath="build/owned-objects/$($Character.ToLower())-$([DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')).json"}

if(!('OwnedObjectScanner' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class OwnedObjectScanner {
 [StructLayout(LayoutKind.Sequential)] public struct MBI { public IntPtr BaseAddress, AllocationBase; public uint AllocationProtect; public IntPtr RegionSize; public uint State, Protect, Type; }
 [DllImport("kernel32.dll",SetLastError=true)] public static extern IntPtr OpenProcess(uint access,bool inherit,int id);
 [DllImport("kernel32.dll",SetLastError=true)] public static extern bool ReadProcessMemory(IntPtr process,IntPtr address,byte[] data,UIntPtr size,out UIntPtr read);
 [DllImport("kernel32.dll",SetLastError=true)] static extern UIntPtr VirtualQueryEx(IntPtr process,IntPtr address,out MBI info,UIntPtr length);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
 public static uint AllocationBaseOf(IntPtr process,uint address) {
  MBI info;
  if(VirtualQueryEx(process,new IntPtr((long)address),out info,(UIntPtr)Marshal.SizeOf(typeof(MBI)))==UIntPtr.Zero) return 0;
  return (uint)info.AllocationBase.ToInt64();
 }
 // Returns [address, value] for every aligned dword in committed private RW memory whose
 // value is in targets. Stops after limit hits.
 public static List<uint[]> FindReferences(IntPtr process,uint[] targets,int limit) {
  var wanted=new HashSet<uint>(targets); var found=new List<uint[]>();
  long address=0x10000; var buffer=new byte[Chunk];
  while(address<0xFFFF0000L && found.Count<limit) {
   MBI info;
   if(VirtualQueryEx(process,new IntPtr(address),out info,(UIntPtr)Marshal.SizeOf(typeof(MBI)))==UIntPtr.Zero) break;
   long start=info.BaseAddress.ToInt64(), size=info.RegionSize.ToInt64();
   if(size<=0) break;
   if(info.State==MEM_COMMIT && info.Type==MEM_PRIVATE && (info.Protect&0xFF)==PAGE_READWRITE && (info.Protect&PAGE_GUARD)==0) {
    for(long offset=0;offset<size && found.Count<limit;offset+=Chunk) {
     long want=Math.Min(Chunk,size-offset); UIntPtr read;
     if(!ReadProcessMemory(process,new IntPtr(start+offset),buffer,(UIntPtr)(ulong)want,out read)) continue;
     int length=(int)read.ToUInt64();
     for(int i=0;i+4<=length && found.Count<limit;i+=4) {
      uint value=BitConverter.ToUInt32(buffer,i);
      if(wanted.Contains(value)) found.Add(new uint[]{(uint)(start+offset+i),value});
     }
    }
   }
   address=start+size;
  }
  return found;
 }
 const uint MEM_COMMIT=0x1000, MEM_PRIVATE=0x20000, PAGE_READWRITE=0x04, PAGE_GUARD=0x100;
 const int Overlap=0x400, Chunk=1<<20;
 // Returns [base, vtable] pairs. Reads only; chunks overlap by Overlap bytes so an object
 // straddling a chunk boundary is still seen once. ownerOffset must be below Overlap-4.
 // anyHeader: skip the vtable test; require a whole-number animation 0-4095 at +0x9C and
 // report the allocation base in place of the vtable.
 public static List<uint[]> Scan(IntPtr process,uint owner,int ownerOffset,uint imageLow,uint imageHigh,bool anyHeader) {
  if(ownerOffset<0 || ownerOffset>Overlap-4 || (ownerOffset&3)!=0) throw new ArgumentException("ownerOffset");
  var found=new List<uint[]>(); var seen=new HashSet<uint>();
  long address=0x10000; var buffer=new byte[Chunk+Overlap];
  while(address<0xFFFF0000L) {
   MBI info;
   if(VirtualQueryEx(process,new IntPtr(address),out info,(UIntPtr)Marshal.SizeOf(typeof(MBI)))==UIntPtr.Zero) break;
   long start=info.BaseAddress.ToInt64(), size=info.RegionSize.ToInt64();
   if(size<=0) break;
   if(info.State==MEM_COMMIT && info.Type==MEM_PRIVATE && (info.Protect&0xFF)==PAGE_READWRITE && (info.Protect&PAGE_GUARD)==0) {
    for(long offset=0;offset<size;offset+=Chunk) {
     long want=Math.Min(Chunk+Overlap,size-offset); UIntPtr read;
     if(!ReadProcessMemory(process,new IntPtr(start+offset),buffer,(UIntPtr)(ulong)want,out read)) continue;
     int length=(int)read.ToUInt64();
     for(int i=0;i+ownerOffset+4<=length && i<Chunk;i+=4) {
      if(BitConverter.ToUInt32(buffer,i+ownerOffset)!=owner) continue;
      uint vtable=BitConverter.ToUInt32(buffer,i);
      if(anyHeader) {
       if(i+0xA0>length) continue;
       float animation=BitConverter.ToSingle(buffer,i+0x9C);
       if(float.IsNaN(animation) || animation<0 || animation>4095 || animation!=(float)Math.Floor(animation)) continue;
       vtable=(uint)info.AllocationBase.ToInt64();
      } else if(vtable<imageLow || vtable>=imageHigh) continue;
      uint objectBase=(uint)(start+offset+i);
      if(seen.Add(objectBase)) found.Add(new uint[]{objectBase,vtable});
     }
    }
   }
   address=start+size;
  }
  return found;
 }
}
'@
}
. "$PSScriptRoot/GameProcess.ps1"
$game=Select-GameProcess $GamePath;$moduleBase=$game.MainModule.BaseAddress.ToInt64()
# 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
$processHandle=[OwnedObjectScanner]::OpenProcess(0x410,$false,$game.Id)
if($processHandle -eq [IntPtr]::Zero){throw 'Could not open runner read-only.'}
function Read-Bytes([long]$Address,[int]$Count) {
    if($Address -le 0 -or $Address -gt [long][uint32]::MaxValue -or $Count -lt 1 -or $Count -gt 4096){throw 'Read exceeds diagnostic bounds.'}
    $bytes=[byte[]]::new($Count);$read=[UIntPtr]::Zero
    if(![OwnedObjectScanner]::ReadProcessMemory($processHandle,[IntPtr]$Address,$bytes,[UIntPtr]::new([uint64]$Count),[ref]$read) -or $read.ToUInt64() -ne $Count){throw 'Read-only probe failed.'}
    return ,$bytes
}
function Try-Bytes([long]$Address,[int]$Count){try{return ,(Read-Bytes $Address $Count)}catch{return $null}}
function U32([long]$Address){[BitConverter]::ToUInt32((Read-Bytes $Address 4),0)}
function Hex([long]$Value){'{0:X8}' -f $Value}
function Float-Value([float]$Value){if([float]::IsNaN($Value) -or [float]::IsInfinity($Value)){return "non-finite"};return $Value}
function Read-Variables([long]$Entity,[int[]]$Ids) {
    $values=[ordered]@{}
    foreach($id in $Ids) {
        if($id -lt 0 -or $id -gt 0x3FF){throw 'Variable id out of range.'}
        $bytes=Try-Bytes ($Entity+4*$id) 4
        $values[('0x{0:x2}' -f $id)]=$(if($bytes){Float-Value ([BitConverter]::ToSingle($bytes,0))}else{'unreadable'})
    }
    return $values
}

$variableIds=@($Variables|ForEach-Object{$_ -split ','}|Where-Object{$_}|ForEach-Object{[Convert]::ToInt32($_.Trim(),$(if($_.Trim() -match '^0x'){16}else{10}))})
if($variableIds.Count -gt 16){throw 'At most 16 variables.'}
if($References -and !$OwnerIsEntity){throw '-References needs -OwnerIsEntity.'}
$observations=[Collections.Generic.List[object]]::new();$reason='Completed';$initialRoot=0
try {
    $pe=U32 ($moduleBase+0x3c)
    if($pe -gt 0x10000 -or (U32 ($moduleBase+$pe+8)) -ne 0x6af3723f -or (U32 ($moduleBase+$pe+24+56)) -ne 0x8bd000){throw 'Unsupported game build; no samples taken.'}
    $initialRoot=U32 ($moduleBase+0x85ea4c)
    if(!$initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){throw 'An active match is required.'}
    $imageLow=[uint32]$moduleBase;$imageHigh=[uint32]($moduleBase+0x8bd000)
    $watch=[Diagnostics.Stopwatch]::StartNew();$previous=''
    do {
        if((U32 ($moduleBase+0x85ea4c)) -ne $initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){$reason='Match changed; stopped before using stale pointers';break}
        $fighters=@()
        for($slot=0;$slot -lt 6;++$slot) {
            $actor=[long](U32 ($initialRoot+0x5e8+4*$slot));if(!$actor){continue}
            $name=[Text.Encoding]::ASCII.GetString((Read-Bytes ($actor+0x310) 32)).Split([char]0)[0]
            if($name -ne $Character){continue}
            $tableEntities=@{}
            for($n=0;$n -lt 6;++$n){$e=U32 ($initialRoot+0x1d4+4*$n);if($e){$tableEntities[[long]$e]=$n}}
            $groups=[ordered]@{}
            $owners=@(if($OwnerIsEntity){$tableEntities.Keys|Where-Object{(U32 ($_+0x330)) -eq $actor}}else{$actor})
            foreach($pair in @($owners|ForEach-Object{[OwnedObjectScanner]::Scan($processHandle,[uint32]$_,$OwnerOffset,$imageLow,$imageHigh,[bool]$AnyHeader)})) {
                $base=[long]$pair[0];$key=Hex $pair[1]
                if(!$groups.Contains($key)){$groups[$key]=[ordered]@{vtable=$(if($AnyHeader){"region $key"}else{$key});count=0;objects=@()}}
                $motion=Try-Bytes ($base+0x9c) 8
                $groups[$key].count++
                $groups[$key].objects+=[ordered]@{address=(Hex $base)
                    fighterTableSlot=$(if($tableEntities.ContainsKey($base)){$tableEntities[$base]}else{$null})
                    animation=$(if($motion){Float-Value ([BitConverter]::ToSingle($motion,0))}else{'unreadable'})
                    previous=$(if($motion){Float-Value ([BitConverter]::ToSingle($motion,4))}else{'unreadable'})
                    owner=(Hex (U32 ($base+$OwnerOffset)))
                    variables=$(if($variableIds.Count){Read-Variables $base $variableIds}else{$null})}
            }
            foreach($group in $groups.Values) {
                $addresses=@($group.objects|ForEach-Object{[Convert]::ToInt64($_.address,16)}|Sort-Object)
                $gaps=@(for($n=1;$n -lt $addresses.Count;++$n){$addresses[$n]-$addresses[$n-1]})
                $group.minimumSpacing=$(if($gaps.Count){'0x{0:X}' -f [long]($gaps|Measure-Object -Minimum).Minimum}else{$null})
            }
            $referenceRows=$null
            if($References) {
                $homes=@($owners|ForEach-Object{[OwnedObjectScanner]::AllocationBaseOf($processHandle,[uint32]$_)})
                $targets=[Collections.Generic.HashSet[uint32]]::new()
                foreach($owner in $owners){[void]$targets.Add([uint32]$owner)}
                foreach($group in $groups.Values){foreach($object in $group.objects) {
                    $address=[uint32][Convert]::ToInt64($object.address,16)
                    if($homes -contains [OwnedObjectScanner]::AllocationBaseOf($processHandle,$address)){[void]$targets.Add($address)}
                }}
                $referenceRows=@(foreach($hit in [OwnedObjectScanner]::FindReferences($processHandle,[uint32[]]@($targets),400)) {
                    $at=[long]$hit[0];$window=Try-Bytes ($at-0x20) 0x40
                    $neighbors=@(if($window){for($n=0;$n -lt 16;++$n){
                        $value=[BitConverter]::ToUInt32($window,4*$n)
                        $mark=$(if($targets.Contains($value)){'target'}elseif($tableEntities.ContainsKey([long]$value)){'entity-slot-'+$tableEntities[[long]$value]}else{''})
                        "$(Hex $value)$(if($mark){' '+$mark})"
                    }})
                    [ordered]@{at=(Hex $at);points=(Hex $hit[1]);region=(Hex ([OwnedObjectScanner]::AllocationBaseOf($processHandle,[uint32]$at)));around=$neighbors}
                })
            }
            $fighters+=[ordered]@{slot=$slot;team=$(if($slot -lt 3){1}else{2});actor=(Hex $actor);groups=@($groups.Values);references=$referenceRows}
        }
        if((U32 ($moduleBase+0x85ea4c)) -ne $initialRoot -or (U32 ($initialRoot+0x168)) -ne 4){$reason='Match changed during sample; discarded sample';break}
        $signature=ConvertTo-Json -InputObject @($fighters|ForEach-Object{@{slot=$_.slot;counts=@($_.groups|ForEach-Object{"$($_.vtable):$($_.count)"})}}) -Depth 6 -Compress
        if($References -or $signature -ne $previous) {
            $sample=[ordered]@{utc=[DateTime]::UtcNow.ToString('o');elapsedMs=$watch.ElapsedMilliseconds;fighters=$fighters}
            $observations.Add($sample);Write-Output "$($watch.ElapsedMilliseconds) ms $signature";$previous=$signature
        }
        if(!$Seconds){break};Start-Sleep -Milliseconds $IntervalMs
    } while($watch.Elapsed.TotalSeconds -lt $Seconds)
} catch {
    $reason=$_.Exception.Message;throw
} finally {
    [void][OwnedObjectScanner]::CloseHandle($processHandle)
    $directory=Split-Path -Parent $OutputPath;if($directory){New-Item -ItemType Directory -Force $directory | Out-Null}
    $report=[ordered]@{gameBuild=26588330;pid=$game.Id;root=(Hex $initialRoot);character=$Character;readOnly=$true
        ownerOffset=('0x{0:X}' -f $OwnerOffset);ownerIsEntity=[bool]$OwnerIsEntity;anyHeader=[bool]$AnyHeader;endReason=$reason;observations=$observations.ToArray()}
    $report | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $OutputPath -Encoding utf8
}
