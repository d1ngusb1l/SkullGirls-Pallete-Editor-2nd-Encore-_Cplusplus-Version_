// Read-only recorder core for scripts/test-pass/record-test-pass.ps1.
// Compiled by Windows PowerShell 5.1 (C# 5): no string interpolation, no ?. or nameof.
// Never writes game memory. Memory access and key state are delegates so the same code
// runs against a simulated process in tests/TestPassRecorderTests.ps1.
//
// One step file has the format of scripts/capture-battle-stats.ps1 (gzip'd JSON lines:
// meta, tick, marker, end), so analyze-battle-stats.py reads it unchanged. Additions:
// "region" lines (objects found through entity context pointers during the step) and
// "verdict" lines (F10/F11), plus fighter palettes and native overlay records in meta.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;

public static class TestPassNative {
    [DllImport("kernel32.dll",SetLastError=true)] public static extern IntPtr OpenProcess(uint access,bool inherit,int id);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool ReadProcessMemory(IntPtr process,IntPtr address,byte[] data,UIntPtr size,out UIntPtr read);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr handle);
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    public static byte[] Read(IntPtr process,long address,int count) {
        var bytes=new byte[count];UIntPtr read;
        if(!ReadProcessMemory(process,new IntPtr(address),bytes,new UIntPtr((uint)count),out read) || read.ToUInt64()!=(ulong)count) return null;
        return bytes;
    }
    public static bool KeyDown(int key){return (GetAsyncKeyState(key)&0x8000)!=0;}
}

public class TestPassRecorder {
    public Func<long,int,byte[]> ReadMemory;
    public Func<int,bool> KeyDown;
    public Action<string> Log;
    public Func<long> Clock;          // milliseconds; Stopwatch when null
    public Action<int> Sleep;         // Thread.Sleep when null
    public long ModuleBase;
    public int IntervalMs=33, MaxPointers=96, MaxObjects=48;
    // Track each fighter's live overlay header ([palette+0x14]+12*index) and every 120-byte
    // record it has pointed to, per sample. Records stay tracked after the header moves away.
    public bool TrackOverlays=false;
    public int MaxOverlayRegions=64;
    public int KeyRedo=0x76, KeyNext=0x77, KeyMarker=0x78, KeyPass=0x79, KeyFail=0x7A; // F7 F8 F9 F10 F11
    public const int RootGlobal=0x85ea4c, ImageSize=0x8bd000;
    public const uint PeTimestamp=0x6af3723f;

    // Reads through ReadProcessMemory and keys through GetAsyncKeyState (Windows).
    public void UseProcess(IntPtr process) {
        ReadMemory=delegate(long address,int count){return TestPassNative.Read(process,address,count);};
        KeyDown=TestPassNative.KeyDown;
    }

    class Region { public string Name; public long Address; public int Size; public byte[] Last; }

    // ---- memory helpers -------------------------------------------------------------
    public byte[] Read(long address,int count) {
        if(address<0x10000 || address>uint.MaxValue || count<1 || count>0x2000) return null;
        try { return ReadMemory(address,count); } catch { return null; }
    }
    public bool TryWord(long address,out uint value) {
        var b=Read(address,4);value=0;if(b==null) return false;
        value=BitConverter.ToUInt32(b,0);return true;
    }
    uint Word(long address) {
        uint value;if(!TryWord(address,out value)) throw new InvalidOperationException("Read-only probe failed.");
        return value;
    }
    static string Hex(long v){return v.ToString("X8");}
    static string Esc(string s){
        var b=new StringBuilder();
        foreach(char c in s){ if(c=='"'||c=='\\') b.Append('\\').Append(c); else if(c<32) b.Append(' '); else b.Append(c); }
        return b.ToString();
    }

    public bool SupportedBuild() {
        uint pe,stamp,size;
        return TryWord(ModuleBase+0x3c,out pe) && pe<=0x10000 && TryWord(ModuleBase+pe+8,out stamp) && stamp==PeTimestamp &&
               TryWord(ModuleBase+pe+24+56,out size) && size==ImageSize;
    }
    // Root of the active match, or 0.
    public uint ActiveRoot() {
        uint root,state;
        if(!TryWord(ModuleBase+RootGlobal,out root) || root==0) return 0;
        if(!TryWord(root+0x168,out state) || state!=4) return 0;
        return root;
    }
    string CharacterName(uint actor) {
        var n=Read(actor+0x310,32);if(n==null) return "";
        var name=Encoding.ASCII.GetString(n);int z=name.IndexOf('\0');if(z>=0) name=name.Substring(0,z);
        return name.Replace("\"","");
    }

    // ---- palettes -------------------------------------------------------------------
    // Same layout as OverlayEditor::AppearanceData / CapturePalette (AppearanceControls.inl,
    // PalettePersistence.inl). Returns null when anything is out of the validated shape.
    string PaletteJson(int slot,uint actor) {
        uint palette,palettes,count,colorTable,colors,lineTable,line,shadowTable,shadow,begin,end;
        var idxBytes=Read(actor+0x330,1);if(idxBytes==null) return null;int index=idxBytes[0];
        if(!TryWord(actor+0x328,out palette) || !TryWord(palette,out palettes) || index>=palettes) return null;
        if(!TryWord(palette+4,out count) || count<1 || count>4096) return null;
        if(!TryWord(palette+8,out colorTable) || !TryWord(colorTable+4*index,out colors) || colors==0) return null;
        if(!TryWord(palette+0x5c,out begin) || !TryWord(palette+0x60,out end) || begin==0 || end<begin || (end-begin)%4!=0 || end-begin>1024) return null;
        var table=Read(begin,(int)(end-begin));if(table==null) return null;
        var sizes=new List<int>();long sum=0;
        for(int band=0;band<table.Length/4;++band){sizes.Add(table[4*band]);sum+=table[4*band];}
        if(sum!=count) return null;
        var data=new byte[4*count];
        for(int offset=0;offset<data.Length;offset+=0x1000) {
            int chunk=Math.Min(0x1000,data.Length-offset);var part=Read(colors+offset,chunk);if(part==null) return null;
            Buffer.BlockCopy(part,0,data,offset,chunk);
        }
        uint shadow1=0,shadow2=0;
        if(!TryWord(palette+0x38,out lineTable) || !TryWord(lineTable+4*index,out line)) return null;
        if(!TryWord(palette+0xc,out shadowTable) || !TryWord(shadowTable+4*index,out shadow) || !TryWord(shadow,out shadow1) || !TryWord(shadow+4,out shadow2)) return null;
        var b=new StringBuilder();
        b.Append("{\"slot\":").Append(slot).Append(",\"character\":\"").Append(Esc(CharacterName(actor))).Append("\",\"paletteIndex\":").Append(index)
         .Append(",\"groupSizes\":[");
        for(int i=0;i<sizes.Count;++i){if(i>0)b.Append(',');b.Append(sizes[i]);}
        b.Append("],\"colors\":[");
        for(int i=0;i<count;++i){if(i>0)b.Append(',');b.Append(BitConverter.ToUInt32(data,4*i));}
        b.Append("],\"lineColor\":").Append(line).Append(",\"superShadowColors\":[").Append(shadow1).Append(',').Append(shadow2).Append("]");
        b.Append(",\"overlays\":").Append(OverlaysJson(palette,index)).Append('}');
        return b.ToString();
    }
    // Native overlay records of one palette number ([palette+0x14]+12*index, 120-byte records),
    // as read by read-character-resources.ps1 for Umbrella. Bytes +84..+95 are kept raw.
    string OverlaysJson(uint palette,int index) {
        uint outer,begin,end;
        if(!TryWord(palette+0x14,out outer) || outer==0 || !TryWord(outer+12*index,out begin) || !TryWord(outer+12*index+4,out end)) return "null";
        if(end<begin || (end-begin)%120!=0 || end-begin>120*16) return "{\"invalid\":true}";
        var b=new StringBuilder("[");
        for(uint a=begin;a<end;a+=120) {
            var r=Read(a,120);if(r==null) return "{\"invalid\":true}";
            uint length=BitConverter.ToUInt32(r,20),capacity=BitConverter.ToUInt32(r,24);
            string name=(length<=15 && capacity==15)?Encoding.ASCII.GetString(r,4,(int)length):"(heap name)";
            uint bandBegin=BitConverter.ToUInt32(r,32),bandEnd=BitConverter.ToUInt32(r,36);
            if(a>begin) b.Append(',');
            b.Append("{\"texture\":\"").Append(Esc(name)).Append("\",\"bands\":[");
            if(bandBegin!=0 && bandEnd>bandBegin && bandEnd-bandBegin<=255) {
                var bands=Read(bandBegin,(int)(bandEnd-bandBegin));
                if(bands!=null) for(int i=0;i<bands.Length;++i){if(i>0)b.Append(',');b.Append(bands[i]);}
            }
            b.Append("],\"lighting\":").Append(r[44]).Append(",\"tint\":").Append(BitConverter.ToUInt32(r,48))
             .Append(",\"head\":\"").Append(BitConverter.ToString(r,0,4)).Append("\",\"tail\":\"").Append(BitConverter.ToString(r,84,12)).Append("\"}");
        }
        return b.Append(']').ToString();
    }
    // JSON array of the palettes of every fighter in the active match ("[]" without a match).
    public string SnapshotPalettes() {
        uint root=ActiveRoot();if(root==0) return "[]";
        var b=new StringBuilder("[");bool first=true;
        for(int slot=0;slot<6;++slot) {
            uint actor;if(!TryWord(root+0x5e8+4*slot,out actor) || actor==0) continue;
            var p=PaletteJson(slot,actor);if(p==null) continue;
            if(!first)b.Append(',');first=false;b.Append(p);
        }
        return b.Append(']').ToString();
    }

    // ---- one step file ------------------------------------------------------------------
    long Now(System.Diagnostics.Stopwatch watch){return Clock!=null?Clock():watch.ElapsedMilliseconds;}
    void Pause(int ms){if(Sleep!=null)Sleep(ms);else System.Threading.Thread.Sleep(ms);}
    void Say(string text){if(Log!=null)Log(text);}

    // Optional command file (chat-driven runs): one word per line, "next", "redo", "marker",
    // "pass" or "fail". Read and deleted on the next poll; acts like the matching key.
    public string ControlPath;

    bool lastRedo,lastNext,lastMarker,lastPass,lastFail;
    // Edge-detected key presses (and control-file commands) since the previous poll.
    void PollKeys(out bool redo,out bool next,out bool marker,out bool pass,out bool fail) {
        bool r=KeyDown(KeyRedo),n=KeyDown(KeyNext),m=KeyDown(KeyMarker),p=KeyDown(KeyPass),f=KeyDown(KeyFail);
        redo=r&&!lastRedo;next=n&&!lastNext;marker=m&&!lastMarker;pass=p&&!lastPass;fail=f&&!lastFail;
        lastRedo=r;lastNext=n;lastMarker=m;lastPass=p;lastFail=f;
        if(ControlPath!=null && File.Exists(ControlPath)) {
            string text="";
            try { text=File.ReadAllText(ControlPath); File.Delete(ControlPath); } catch { return; }
            foreach(var raw in text.Split(new[]{'\n','\r',' ',','},StringSplitOptions.RemoveEmptyEntries)) {
                var word=raw.Trim().ToLowerInvariant();
                if(word=="next")next=true; else if(word=="redo")redo=true; else if(word=="marker")marker=true;
                else if(word=="pass")pass=true; else if(word=="fail")fail=true;
            }
        }
    }
    // Waits (polling keys) for an active match, then records until F8 (next), F7 (redo),
    // the match ends, or maxSeconds pass. Returns "next", "redo", "timeout", "match-ended"
    // or "no-game". stepJson is copied into meta. A file is written only once a match is active.
    // Polls keys until a match is active. Returns "match", "next" (F8), "redo" (F7) or "no-game".
    public string WaitForMatch() {
        bool redo,next,marker,pass,fail;PollKeys(out redo,out next,out marker,out pass,out fail);
        bool waitingSaid=false;
        while(true) {
            uint pe;if(!TryWord(ModuleBase,out pe)) return "no-game";
            if(ActiveRoot()!=0) return "match";
            if(!waitingSaid){Say("Waiting for a match (F8 skips this step)...");waitingSaid=true;}
            PollKeys(out redo,out next,out marker,out pass,out fail);
            if(next) return "next";
            if(redo) return "redo";
            Pause(100);
        }
    }
    // Adds regions for overlay headers and records not tracked yet: "ovh<slot>@<address>" (12 bytes:
    // begin, end, capacity) and "ovr<address>" (one 120-byte record), each announced by a region line.
    void TrackOverlayRegions(uint root,List<Region> regions,HashSet<long> known,StreamWriter w,long ms,ref int added) {
        for(int slot=0;slot<6 && added<MaxOverlayRegions;++slot) {
            uint actor,palette,outer,begin,end;
            if(!TryWord(root+0x5e8+4*slot,out actor) || actor==0 || !TryWord(actor+0x328,out palette) || palette==0)continue;
            var idx=Read(actor+0x330,1);if(idx==null || !TryWord(palette+0x14,out outer) || outer==0)continue;
            long header=outer+12L*idx[0];
            if(known.Add(header)) {
                string name="ovh"+slot+"@"+Hex(header);
                regions.Add(new Region{Name=name,Address=header,Size=12});++added;
                w.WriteLine("{\"type\":\"region\",\"ms\":"+ms+",\"name\":\""+name+"\",\"size\":12,\"owner\":\"slot"+slot+"\",\"field\":\"overlay-header\",\"paletteIndex\":"+idx[0]+"}");
            }
            if(!TryWord(header,out begin) || !TryWord(header+4,out end) || end<begin || (end-begin)%120!=0 || end-begin>120*16)continue;
            for(long a=begin;a<end && added<MaxOverlayRegions;a+=120) {
                if(!known.Add(a))continue;
                string name="ovr"+Hex(a);
                regions.Add(new Region{Name=name,Address=a,Size=120});++added;
                w.WriteLine("{\"type\":\"region\",\"ms\":"+ms+",\"name\":\""+name+"\",\"size\":120,\"owner\":\"slot"+slot+"\",\"field\":\"overlay-record\"}");
            }
        }
    }
    // Waits for an active match, then records until F8 (next), F7 (redo), the match ends, or
    // maxSeconds pass. Returns "next", "redo", "timeout", "match-ended" or "no-game". stepJson
    // is copied into meta. A file is written only once a match is active.
    public string RunStep(string path,string stepJson,int maxSeconds) {
        var watch=System.Diagnostics.Stopwatch.StartNew();
        string waited=WaitForMatch();if(waited!="match") return waited;
        uint root=ActiveRoot();
        bool redo,next,marker,pass,fail;
        var regions=new List<Region>();var known=new HashSet<long>();
        regions.Add(new Region{Name="root",Address=root,Size=0x2000});known.Add(root);
        var meta=new StringBuilder();
        meta.Append("{\"type\":\"meta\",\"gameBuild\":26588330,\"recorder\":\"test-pass\",\"root\":\"").Append(Hex(root)).Append("\",\"step\":").Append(stepJson).Append(",\"fighters\":[");
        var entities=new List<KeyValuePair<string,uint>>();
        for(int slot=0;slot<6;++slot) {
            uint actor=Word(root+0x5e8+4*slot),entity=Word(root+0x1d4+4*slot);
            string name=actor!=0?CharacterName(actor):"";
            if(slot>0)meta.Append(',');
            meta.Append("{\"slot\":").Append(slot).Append(",\"actor\":\"").Append(Hex(actor)).Append("\",\"entity\":\"").Append(Hex(entity)).Append("\",\"character\":\"").Append(Esc(name)).Append("\"}");
            if(actor!=0 && known.Add(actor))regions.Add(new Region{Name="actor"+slot,Address=actor,Size=0x1000});
            if(entity!=0 && known.Add(entity)){regions.Add(new Region{Name="entity"+slot,Address=entity,Size=0x1000});entities.Add(new KeyValuePair<string,uint>("entity"+slot,entity));}
        }
        meta.Append("],\"pointers\":[");
        var rootBytes=Read(root,0x2000);int pointers=0;
        if(rootBytes!=null)for(int offset=0;offset<0x2000 && pointers<MaxPointers;offset+=4) {
            uint target=BitConverter.ToUInt32(rootBytes,offset);
            if(target<0x10000 || (target&3)!=0 || (target>=ModuleBase && target<ModuleBase+ImageSize) || known.Contains(target))continue;
            if(Read(target,0x400)==null)continue;
            known.Add(target);
            regions.Add(new Region{Name="ptr"+offset.ToString("X4"),Address=target,Size=0x400});
            if(pointers>0)meta.Append(',');
            meta.Append("{\"field\":\"0x").Append(offset.ToString("X4")).Append("\",\"address\":\"").Append(Hex(target)).Append("\"}");
            ++pointers;
        }
        meta.Append("],\"palettes\":").Append(SnapshotPalettes()).Append(",\"regions\":[");
        for(int i=0;i<regions.Count;++i){if(i>0)meta.Append(',');meta.Append("{\"name\":\"").Append(regions[i].Name).Append("\",\"size\":").Append(regions[i].Size).Append('}');}
        meta.Append("]}");
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
        string reason="timeout";int ticks=0,markers=0,objects=0,overlayRegions=0;
        using(var file=File.Create(path))using(var zip=new GZipStream(file,CompressionLevel.Optimal))using(var w=new StreamWriter(zip,new UTF8Encoding(false))) {
            w.WriteLine(meta.ToString());
            long start=Now(watch);
            while(Now(watch)-start<(long)maxSeconds*1000) {
                long ms=Now(watch)-start;
                PollKeys(out redo,out next,out marker,out pass,out fail);
                if(marker){++markers;w.WriteLine("{\"type\":\"marker\",\"ms\":"+ms+",\"marker\":"+markers+"}");Say("Marker "+markers+" at "+(ms/1000.0).ToString("0.0",CultureInfo.InvariantCulture)+" s");}
                if(pass||fail){w.WriteLine("{\"type\":\"verdict\",\"ms\":"+ms+",\"verdict\":\""+(pass?"pass":"fail")+"\"}");Say(pass?"Noted: looked right (F10)":"Noted: looked wrong (F11)");}
                if(next){reason="next";break;}
                if(redo){reason="redo";break;}
                uint nowRoot,state;
                if(!TryWord(ModuleBase+RootGlobal,out nowRoot)){reason="no-game";break;}
                if(nowRoot!=root || !TryWord(root+0x168,out state) || state!=4){reason="match-ended";break;}
                var line=new StringBuilder();line.Append("{\"type\":\"tick\",\"ms\":").Append(ms).Append(",\"changes\":{");
                bool any=false;
                foreach(var region in regions) {
                    var now=Read(region.Address,region.Size);if(now==null)continue;
                    for(int offset=0;offset<region.Size;offset+=4) {
                        if(region.Last!=null && now[offset]==region.Last[offset] && now[offset+1]==region.Last[offset+1] && now[offset+2]==region.Last[offset+2] && now[offset+3]==region.Last[offset+3])continue;
                        if(any)line.Append(',');any=true;
                        line.Append('"').Append(region.Name).Append(':').Append(offset.ToString("X")).Append("\":\"").Append(BitConverter.ToUInt32(now,offset).ToString("X8")).Append('"');
                    }
                    region.Last=now;
                }
                line.Append("}}");
                if(any || ticks==0)w.WriteLine(line.ToString());
                // Helpers (Hungern, head drones, chair, tears) reached through an entity's context
                // pointers (+0x2D4..+0x2E4, native 0x48BEC0) become regions from the next tick on.
                foreach(var e in entities) {
                    if(objects>=MaxObjects)break;
                    for(int field=0x2d4;field<=0x2e4 && objects<MaxObjects;field+=4) {
                        uint target;if(!TryWord(e.Value+field,out target))continue;
                        if(target<0x10000 || (target&3)!=0 || (target>=ModuleBase && target<ModuleBase+ImageSize) || known.Contains(target))continue;
                        if(Read(target,0x400)==null)continue;
                        known.Add(target);++objects;
                        string name="obj"+Hex(target);
                        regions.Add(new Region{Name=name,Address=target,Size=0x400});
                        w.WriteLine("{\"type\":\"region\",\"ms\":"+ms+",\"name\":\""+name+"\",\"size\":1024,\"owner\":\""+e.Key+"\",\"field\":\"0x"+field.ToString("X3")+"\"}");
                    }
                }
                if(TrackOverlays)TrackOverlayRegions(root,regions,known,w,ms,ref overlayRegions);
                ++ticks;Pause(IntervalMs);
            }
            w.WriteLine("{\"type\":\"end\",\"ms\":"+(Now(watch)-start)+",\"ticks\":"+ticks+",\"markers\":"+markers+",\"objects\":"+objects+",\"reason\":\""+reason+"\"}");
        }
        return reason;
    }
}
