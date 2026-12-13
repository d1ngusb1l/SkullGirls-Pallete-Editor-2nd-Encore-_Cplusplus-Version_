# Read-only capture for locating health, meter, undizzy and combo count (battle-stat conditions).
# Never writes game memory and never enables a trigger. Analyse the output with
# scripts/analyze-battle-stats.py; see docs/BATTLE-STAT-INVESTIGATION.md for the protocol.
#
#   powershell -ExecutionPolicy Bypass -File scripts/capture-battle-stats.ps1 -Label attack -Seconds 60
#
# Each tick (about 30 per second) it reads the match root (0x2000 bytes), every fighter actor
# (root+0x5E8 table, 0x1000 bytes each), every fighter entity (root+0x1D4 table, 0x1000 bytes
# each) and up to -MaxPointers heap blocks that the root points at (0x400 bytes each, chosen
# once at start). The first tick is stored whole; later ticks store only the dwords that changed.
# Press F9 at any time to drop a numbered marker into the capture (for example right after a
# combo ends); markers help the analysis but are optional.
# Output is gzip'd JSON lines under ignored build/ by default. It contains process pointers;
# it is research evidence for this build only and is not shipped.
param(
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Za-z0-9_-]{1,32}$')][string]$Label,
    [ValidateRange(5,300)][int]$Seconds=60,
    [ValidateRange(0,256)][int]$MaxPointers=96,
    [string]$OutputPath='',
    [string]$GamePath=''
)
$ErrorActionPreference='Stop'
if(!$OutputPath){$OutputPath="build/battle-stat-captures/$Label-$([DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss')).jsonl.gz"}

if(!('BattleStatCapture' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
public static class BattleStatCapture {
    [DllImport("kernel32.dll",SetLastError=true)] public static extern IntPtr OpenProcess(uint access,bool inherit,int id);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool ReadProcessMemory(IntPtr process,IntPtr address,byte[] data,UIntPtr size,out UIntPtr read);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    public static byte[] Read(IntPtr process,long address,int count) {
        if(address<=0 || address>uint.MaxValue || count<1 || count>0x2000) return null;
        var bytes=new byte[count];UIntPtr read;
        if(!ReadProcessMemory(process,new IntPtr(address),bytes,new UIntPtr((uint)count),out read) || read.ToUInt64()!=(ulong)count) return null;
        return bytes;
    }
    public static uint Word(IntPtr process,long address) {
        var b=Read(process,address,4);if(b==null) throw new InvalidOperationException("Read-only probe failed.");
        return BitConverter.ToUInt32(b,0);
    }
    class Region { public string Name; public long Address; public int Size; public byte[] Last; }
    static string Hex(long v){return v.ToString("X8");}
    // Returns the end reason. Writes one JSON object per line.
    public static string Run(IntPtr process,long moduleBase,uint root,int seconds,int maxPointers,string path) {
        var regions=new List<Region>();
        regions.Add(new Region{Name="root",Address=root,Size=0x2000});
        var known=new HashSet<long>();known.Add(root);
        var meta=new StringBuilder();
        meta.Append("{\"type\":\"meta\",\"gameBuild\":26588330,\"root\":\"").Append(Hex(root)).Append("\",\"fighters\":[");
        for(int slot=0;slot<6;++slot) {
            uint actor=Word(process,root+0x5e8+4*slot),entity=Word(process,root+0x1d4+4*slot);
            string name="";
            if(actor!=0){var n=Read(process,actor+0x310,32);if(n!=null){name=Encoding.ASCII.GetString(n);int z=name.IndexOf('\0');if(z>=0)name=name.Substring(0,z);}}
            if(slot>0)meta.Append(',');
            meta.Append("{\"slot\":").Append(slot).Append(",\"actor\":\"").Append(Hex(actor)).Append("\",\"entity\":\"").Append(Hex(entity)).Append("\",\"character\":\"").Append(name.Replace("\"","")).Append("\"}");
            if(actor!=0 && known.Add(actor))regions.Add(new Region{Name="actor"+slot,Address=actor,Size=0x1000});
            if(entity!=0 && known.Add(entity))regions.Add(new Region{Name="entity"+slot,Address=entity,Size=0x1000});
        }
        meta.Append("],\"pointers\":[");
        // Heap blocks the root points at, in field order, readable and not already covered.
        var rootBytes=Read(process,root,0x2000);int pointers=0;
        if(rootBytes!=null)for(int offset=0;offset<0x2000 && pointers<maxPointers;offset+=4) {
            uint target=BitConverter.ToUInt32(rootBytes,offset);
            if(target<0x10000 || (target&3)!=0 || (target>=moduleBase && target<moduleBase+0x8bd000) || known.Contains(target))continue;
            if(Read(process,target,0x400)==null)continue;
            known.Add(target);
            regions.Add(new Region{Name="ptr"+offset.ToString("X4"),Address=target,Size=0x400});
            if(pointers>0)meta.Append(',');
            meta.Append("{\"field\":\"0x").Append(offset.ToString("X4")).Append("\",\"address\":\"").Append(Hex(target)).Append("\"}");
            ++pointers;
        }
        meta.Append("],\"regions\":[");
        for(int i=0;i<regions.Count;++i){if(i>0)meta.Append(',');meta.Append("{\"name\":\"").Append(regions[i].Name).Append("\",\"size\":").Append(regions[i].Size).Append('}');}
        meta.Append("]}");
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
        using(var file=File.Create(path))using(var zip=new GZipStream(file,CompressionLevel.Optimal))using(var w=new StreamWriter(zip,new UTF8Encoding(false))) {
            w.WriteLine(meta.ToString());
            var watch=System.Diagnostics.Stopwatch.StartNew();int ticks=0,markers=0;bool f9=false;string reason="Completed";
            while(watch.Elapsed.TotalSeconds<seconds) {
                bool down=(GetAsyncKeyState(0x78)&0x8000)!=0;
                if(down && !f9){++markers;w.WriteLine("{\"type\":\"marker\",\"ms\":"+watch.ElapsedMilliseconds+",\"marker\":"+markers+"}");Console.WriteLine("Marker "+markers+" at "+watch.Elapsed.TotalSeconds.ToString("0.0")+" s");}
                f9=down;
                uint nowRoot;try{nowRoot=Word(process,moduleBase+0x85ea4c);}catch{reason="Game unreadable";break;}
                if(nowRoot!=root || Word(process,root+0x168)!=4){reason="Match changed; stopped before using stale pointers";break;}
                var line=new StringBuilder();line.Append("{\"type\":\"tick\",\"ms\":").Append(watch.ElapsedMilliseconds).Append(",\"changes\":{");
                bool any=false;
                foreach(var region in regions) {
                    var now=Read(process,region.Address,region.Size);if(now==null)continue;
                    for(int offset=0;offset<region.Size;offset+=4) {
                        if(region.Last!=null && now[offset]==region.Last[offset] && now[offset+1]==region.Last[offset+1] && now[offset+2]==region.Last[offset+2] && now[offset+3]==region.Last[offset+3])continue;
                        if(any)line.Append(',');any=true;
                        line.Append('"').Append(region.Name).Append(':').Append(offset.ToString("X")).Append("\":\"").Append(BitConverter.ToUInt32(now,offset).ToString("X8")).Append('"');
                    }
                    region.Last=now;
                }
                line.Append("}}");
                if(any || ticks==0)w.WriteLine(line.ToString());
                ++ticks;System.Threading.Thread.Sleep(30);
            }
            w.WriteLine("{\"type\":\"end\",\"ms\":"+watch.ElapsedMilliseconds+",\"ticks\":"+ticks+",\"markers\":"+markers+",\"reason\":\""+reason+"\"}");
            return reason+" ("+ticks+" ticks, "+markers+" markers, "+regions.Count+" regions)";
        }
    }
}
'@
}
. "$PSScriptRoot/GameProcess.ps1"
$game=Select-GameProcess $GamePath;$moduleBase=$game.MainModule.BaseAddress.ToInt64()
# 0x410 = PROCESS_QUERY_INFORMATION | PROCESS_VM_READ. No write access is requested.
$processHandle=[BattleStatCapture]::OpenProcess(0x410,$false,$game.Id)
if($processHandle -eq [IntPtr]::Zero){throw 'Could not open the game read-only.'}
try {
    $pe=[BattleStatCapture]::Word($processHandle,$moduleBase+0x3c)
    if($pe -gt 0x10000 -or [BattleStatCapture]::Word($processHandle,$moduleBase+$pe+8) -ne 0x6af3723f -or [BattleStatCapture]::Word($processHandle,$moduleBase+$pe+24+56) -ne 0x8bd000){throw 'Unsupported game build; nothing captured.'}
    $root=[BattleStatCapture]::Word($processHandle,$moduleBase+0x85ea4c)
    if(!$root -or [BattleStatCapture]::Word($processHandle,$root+0x168) -ne 4){throw 'An active match is required (start Training mode first).'}
    $full=[IO.Path]::GetFullPath((Join-Path (Get-Location) $OutputPath))
    Write-Output "Capturing '$Label' for $Seconds s. Switch to the game now. Press F9 to drop a marker."
    $result=[BattleStatCapture]::Run($processHandle,$moduleBase,$root,$Seconds,$MaxPointers,$full)
    Write-Output "Done: $result"
    Write-Output "Saved $full"
} finally {
    [void][BattleStatCapture]::CloseHandle($processHandle)
}
