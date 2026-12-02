#pragma once
// Native port of scripts/prepare-dll-preview.py.
//
// Builds sprite-preview.bin (SGMULT1 index + one SGPOSE6 section per playable
// character) and sprite-preview.json from the user's installed data01 archives.
// The output must be byte-identical to the Python reference for the same input;
// keep the two in step when the format changes.
//
// Unlike the Python script, art banks are never loaded whole: the editor runs
// inside the 32-bit game process, so channel payloads are read from the archive
// by offset while the section is written.
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <json.hpp>

namespace SpritePreviewPreparation {

struct Error : std::runtime_error {using std::runtime_error::runtime_error;};
struct Cancelled : std::runtime_error {Cancelled():std::runtime_error("Preview preparation was cancelled."){}};

constexpr uint64_t MaxCharacterAsset=128ull*1024*1024;
constexpr uint64_t MaxBundle=4ull*1024*1024*1024;
constexpr uint64_t MaxArchiveAsset=512ull*1024*1024;

struct PlayableCharacter {const char* display;const char* asset;};
inline constexpr std::array<PlayableCharacter,18> PlayableCharacters={{
    {"Filia","filia"},{"Cerebella","cerebella"},{"Peacock","peacock"},
    {"Parasoul","parasoul"},{"MsFortune","msfortune"},{"Painwheel","painwheel"},
    {"Valentine","valentine"},{"Double","double"},{"Squigly","squigly"},
    {"BigBand","bigband"},{"Eliza","eliza"},{"Fukua","fukua"},
    {"Beowulf","beowulf"},{"RoboFortune","robofortune"},{"Annie","annie"},
    {"Umbrella","umbrella"},{"BlackDahlia","blackdahlia"},{"Marie","marie"},
}};

// ---------------------------------------------------------------- SHA-256

class Sha256 {
public:
    Sha256(){Reset();}
    void Reset() {
        state={0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
        bufferLength=0;totalBytes=0;
    }
    void Update(const void* data,size_t size) {
        auto bytes=static_cast<const uint8_t*>(data);
        totalBytes+=size;
        while(size) {
            const size_t take=(std::min)(size,size_t(64)-bufferLength);
            std::memcpy(buffer.data()+bufferLength,bytes,take);
            bufferLength+=take;bytes+=take;size-=take;
            if(bufferLength==64){Block(buffer.data());bufferLength=0;}
        }
    }
    std::string HexDigest() {
        const uint64_t bits=totalBytes*8;
        const uint8_t pad=0x80;Update(&pad,1);
        const uint8_t zero=0;
        while(bufferLength!=56)Update(&zero,1);
        uint8_t length[8];
        for(int i=0;i<8;++i)length[i]=static_cast<uint8_t>(bits>>(56-8*i));
        Update(length,8);
        static const char* hex="0123456789abcdef";
        std::string result;result.reserve(64);
        for(uint32_t word:state)for(int shift=24;shift>=0;shift-=8) {
            const uint8_t byte=static_cast<uint8_t>(word>>shift);
            result.push_back(hex[byte>>4]);result.push_back(hex[byte&15]);
        }
        Reset();
        return result;
    }
    static std::string Of(const void* data,size_t size){Sha256 h;h.Update(data,size);return h.HexDigest();}
private:
    static uint32_t Rotr(uint32_t v,int n){return (v>>n)|(v<<(32-n));}
    void Block(const uint8_t* p) {
        static constexpr uint32_t k[64]={
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];
        for(int i=0;i<16;++i)w[i]=(uint32_t(p[i*4])<<24)|(uint32_t(p[i*4+1])<<16)|(uint32_t(p[i*4+2])<<8)|p[i*4+3];
        for(int i=16;i<64;++i) {
            const uint32_t s0=Rotr(w[i-15],7)^Rotr(w[i-15],18)^(w[i-15]>>3);
            const uint32_t s1=Rotr(w[i-2],17)^Rotr(w[i-2],19)^(w[i-2]>>10);
            w[i]=w[i-16]+s0+w[i-7]+s1;
        }
        uint32_t a=state[0],b=state[1],c=state[2],d=state[3],e=state[4],f=state[5],g=state[6],h=state[7];
        for(int i=0;i<64;++i) {
            const uint32_t t1=h+(Rotr(e,6)^Rotr(e,11)^Rotr(e,25))+((e&f)^(~e&g))+k[i]+w[i];
            const uint32_t t2=(Rotr(a,2)^Rotr(a,13)^Rotr(a,22))+((a&b)^(a&c)^(b&c));
            h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
        }
        state[0]+=a;state[1]+=b;state[2]+=c;state[3]+=d;state[4]+=e;state[5]+=f;state[6]+=g;state[7]+=h;
    }
    std::array<uint32_t,8> state{};
    std::array<uint8_t,64> buffer{};
    size_t bufferLength=0;
    uint64_t totalBytes=0;
};

// ------------------------------------------------- Python text semantics

// Strict UTF-8 validation matching bytes.decode('utf-8').
inline bool ValidUtf8(std::string_view text) {
    size_t i=0;
    while(i<text.size()) {
        const uint8_t lead=static_cast<uint8_t>(text[i]);
        if(lead<0x80){++i;continue;}
        size_t extra=0;uint32_t cp=0,minimum=0;
        if(lead>=0xC2 && lead<=0xDF){extra=1;cp=lead&0x1F;minimum=0x80;}
        else if(lead>=0xE0 && lead<=0xEF){extra=2;cp=lead&0x0F;minimum=0x800;}
        else if(lead>=0xF0 && lead<=0xF4){extra=3;cp=lead&0x07;minimum=0x10000;}
        else return false;
        if(text.size()-i<=extra)return false;
        for(size_t j=1;j<=extra;++j) {
            const uint8_t next=static_cast<uint8_t>(text[i+j]);
            if((next&0xC0)!=0x80)return false;
            cp=(cp<<6)|(next&0x3F);
        }
        if(cp<minimum || cp>0x10FFFF || (cp>=0xD800 && cp<=0xDFFF))return false;
        i+=extra+1;
    }
    return true;
}

// str.isspace() for a single code point.
inline bool PythonSpace(uint32_t cp) {
    return (cp>=0x09 && cp<=0x0D) || (cp>=0x1C && cp<=0x20) || cp==0x85 || cp==0xA0 || cp==0x1680 ||
        (cp>=0x2000 && cp<=0x200A) || cp==0x2028 || cp==0x2029 || cp==0x202F || cp==0x205F || cp==0x3000;
}

// str.strip() on already-validated UTF-8.
inline std::string PythonStrip(const std::string& text) {
    struct Point {uint32_t cp;size_t begin,end;};
    std::vector<Point> points;
    for(size_t i=0;i<text.size();) {
        const uint8_t lead=static_cast<uint8_t>(text[i]);
        const size_t length=lead<0x80?1:lead<0xE0?2:lead<0xF0?3:4;
        uint32_t cp=length==1?lead:length==2?(lead&0x1F):length==3?(lead&0x0F):(lead&0x07);
        for(size_t j=1;j<length && i+j<text.size();++j)cp=(cp<<6)|(static_cast<uint8_t>(text[i+j])&0x3F);
        points.push_back({cp,i,(std::min)(i+length,text.size())});
        i+=length;
    }
    size_t first=0,last=points.size();
    while(first<last && PythonSpace(points[first].cp))++first;
    while(last>first && PythonSpace(points[last-1].cp))--last;
    if(first==last)return {};
    return text.substr(points[first].begin,points[last-1].end-points[first].begin);
}

// --------------------------------------------------------- GFS archives

struct ArchiveEntry {
    std::filesystem::path archive;
    uint64_t offset=0,size=0;
};

// Mirrors asset(): the whole entry table is validated before any lookup.
class ArchiveIndex {
public:
    static ArchiveIndex Load(const std::filesystem::path& path) {
        std::ifstream f(path,std::ios::binary);
        if(!f)throw Error("Could not open local archive: "+path.filename().string());
        f.seekg(0,std::ios::end);
        const uint64_t fileSize=static_cast<uint64_t>(f.tellg());
        f.seekg(0);
        auto readExact=[&](void* data,size_t size)->bool{
            f.read(static_cast<char*>(data),static_cast<std::streamsize>(size));
            return static_cast<size_t>(f.gcount())==size;
        };
        auto bigEndian=[](const uint8_t* bytes,size_t count){uint64_t v=0;for(size_t i=0;i<count;++i)v=(v<<8)|bytes[i];return v;};
        uint8_t header[51];
        if(!readExact(header,51))throw Error("Truncated GFS header");
        const uint64_t dataOffset=bigEndian(header,4),count=bigEndian(header+43,8);
        if(dataOffset<51 || dataOffset>fileSize || count>100000)throw Error("Invalid GFS header bounds");
        ArchiveIndex index;index.path=path;
        uint64_t offset=dataOffset;
        std::string name;
        for(uint64_t i=0;i<count;++i) {
            uint8_t raw[8];
            if(!readExact(raw,8))throw Error("Truncated GFS entry length");
            const uint64_t length=bigEndian(raw,8);
            if(length<1 || length>4096)throw Error("Invalid GFS entry name length");
            name.resize(static_cast<size_t>(length));
            uint8_t rawSize[8],reserved[4];
            const bool okName=readExact(name.data(),name.size());
            const bool okSize=okName && readExact(rawSize,8);
            const bool okReserved=okSize && readExact(reserved,4);
            if(!okReserved)throw Error("Truncated GFS entry");
            for(char ch:name)if(static_cast<uint8_t>(ch)>=0x80)throw Error("Invalid GFS entry name encoding");
            const uint64_t size=bigEndian(rawSize,8);
            if(!index.entries.emplace(name,std::make_pair(offset,size)).second)throw Error("Duplicate GFS entry name");
            if(offset>fileSize || size>fileSize-offset)throw Error("GFS asset exceeds archive bounds");
            offset+=size;
        }
        if(static_cast<uint64_t>(f.tellg())!=dataOffset)throw Error("GFS entry table does not match its asset offset");
        return index;
    }
    // Returns the entry, or nullopt when asset() would raise ValueError for it.
    std::optional<ArchiveEntry> Find(const std::string& name) const {
        auto found=entries.find(name);
        if(found==entries.end() || found->second.second>MaxArchiveAsset)return std::nullopt;
        return ArchiveEntry{path,found->second.first,found->second.second};
    }
private:
    std::filesystem::path path;
    std::map<std::string,std::pair<uint64_t,uint64_t>> entries;
};

class ArchiveSet {
public:
    explicit ArchiveSet(std::filesystem::path dataFolder):folder(std::move(dataFolder)) {}
    // first_asset(): first candidate archive that exists and yields the entry.
    ArchiveEntry First(std::initializer_list<const char*> candidates,const std::string& name) {
        for(const char* archive:candidates) {
            const auto path=folder/archive;
            std::error_code ec;
            if(!std::filesystem::exists(path,ec))continue;
            const ArchiveIndex* index=Index(archive,path);
            if(!index)continue;
            if(auto entry=index->Find(name))return *entry;
        }
        throw Error("Missing local archive asset: "+name);
    }
    static std::vector<uint8_t> Read(const ArchiveEntry& entry) {
        std::vector<uint8_t> data(static_cast<size_t>(entry.size));
        ReadSlice(entry,0,data.data(),data.size());
        return data;
    }
    static void ReadSlice(const ArchiveEntry& entry,uint64_t offset,void* target,size_t size) {
        std::ifstream f(entry.archive,std::ios::binary);
        if(!f)throw Error("Could not open local archive: "+entry.archive.filename().string());
        f.seekg(static_cast<std::streamoff>(entry.offset+offset));
        f.read(static_cast<char*>(target),static_cast<std::streamsize>(size));
        if(static_cast<size_t>(f.gcount())!=size)throw Error("Truncated GFS asset");
    }
private:
    const ArchiveIndex* Index(const std::string& key,const std::filesystem::path& path) {
        auto found=cache.find(key);
        if(found==cache.end()) {
            std::unique_ptr<ArchiveIndex> loaded;
            try {loaded=std::make_unique<ArchiveIndex>(ArchiveIndex::Load(path));}
            catch(const Error&) {}
            found=cache.emplace(key,std::move(loaded)).first;
        }
        return found->second.get();
    }
    std::filesystem::path folder;
    std::map<std::string,std::unique_ptr<ArchiveIndex>> cache;
};

// Random-access reads from one archive entry through a kept-open stream.
class EntryReader {
public:
    explicit EntryReader(const ArchiveEntry& source):entry(source),file(source.archive,std::ios::binary) {
        if(!file)throw Error("Could not open local archive: "+source.archive.filename().string());
    }
    uint64_t Size() const {return entry.size;}
    void Read(uint64_t offset,std::vector<uint8_t>& target,size_t size) {
        target.resize(size);
        file.clear();
        file.seekg(static_cast<std::streamoff>(entry.offset+offset));
        file.read(reinterpret_cast<char*>(target.data()),static_cast<std::streamsize>(size));
        if(static_cast<size_t>(file.gcount())!=size)throw Error("Truncated GFS asset");
    }
private:
    ArchiveEntry entry;
    std::ifstream file;
};

// --------------------------------------------------------- FOIT parsing

class Cursor {
public:
    Cursor(const std::vector<uint8_t>& source,size_t position=0):data(&source),pos(position) {}
    const uint8_t* Take(size_t n) {
        if(pos>data->size() || n>data->size()-pos)throw Error("Truncated FOIT");
        const uint8_t* result=data->data()+pos;pos+=n;return result;
    }
    uint32_t Num(size_t n) {
        const uint8_t* bytes=Take(n);uint32_t value=0;
        for(size_t i=n;i-->0;)value=(value<<8)|bytes[i];
        return value;
    }
    int32_t Int() {return static_cast<int32_t>(Num(4));}
    size_t Position() const {return pos;}
    size_t Size() const {return data->size();}
private:
    const std::vector<uint8_t>* data;
    size_t pos;
};

struct LayerInfo {
    uint16_t cols=0,rows=0;
    std::vector<uint16_t> tiles;
    uint8_t flags=0;
    uint32_t offset=0;
    std::array<uint32_t,3> sizes{};
};

struct SpriteRecord {
    int32_t originX=0,originY=0;
    uint8_t bank=0;
    std::array<std::optional<LayerInfo>,8> layers;
    std::array<std::pair<int32_t,int32_t>,8> offsets{};
};

struct TimelineFrame {
    std::array<uint16_t,3> sprites{};
    uint32_t duration=1;
    bool advanceImmediately=false;
    uint32_t bodySprite=0;
};
using Timeline=std::vector<TimelineFrame>;

inline LayerInfo ReadLayer(Cursor& c) {
    LayerInfo info;
    const uint32_t total=c.Num(2);info.cols=static_cast<uint16_t>(c.Num(2));info.rows=static_cast<uint16_t>(c.Num(2));
    const uint32_t used=c.Num(2);info.flags=static_cast<uint8_t>(c.Num(1));
    if(total!=uint32_t(info.cols)*info.rows || info.cols>149 || info.rows>149 || (info.flags&40)!=40)throw Error("Invalid tiles");
    if(info.flags&4)c.Take(8);
    const size_t maskBytes=(total+7)/8;
    if(info.flags&16) {
        const uint8_t* mask=c.Take(maskBytes);
        for(uint32_t i=0;i<total;++i)if(mask[i/8]&(1u<<(i%8)))info.tiles.push_back(static_cast<uint16_t>(i));
    }
    if(info.tiles.size()!=used)throw Error("Invalid mask");
    info.offset=c.Num(4);
    for(auto& size:info.sizes)size=c.Num(4);
    return info;
}

inline std::pair<std::vector<SpriteRecord>,size_t> ReadFrameTable(const std::vector<uint8_t>& foit,uint64_t mainArtSize) {
    static const uint8_t version[8]={'V','R','S','N',9,0,0,0};
    if(foit.size()<12 || std::memcmp(foit.data()+4,version,8)!=0)throw Error("Expected version 9");
    const size_t end=foit.size()>41?(std::min)(size_t(300011),foit.size()-41):0;
    for(size_t start=5;start<end;++start) {
        if(foit[start-5]!=1 || foit[start+9]!=0 || !(foit[start+10]&1))continue;
        Cursor c(foit,start-4);
        try {
            const uint32_t count=c.Num(4);
            if(count==0 || count>=20000 || count>(foit.size()-start)/57)continue;
            Cursor first(foit,start+11);
            const LayerInfo firstLayer=ReadLayer(first);
            const bool empty=firstLayer.tiles.empty() && firstLayer.offset==0;
            if((!empty && firstLayer.tiles.empty()) || firstLayer.cols>149 || firstLayer.rows>149 || firstLayer.offset>mainArtSize)continue;
            std::vector<SpriteRecord> records;records.reserve(count);
            for(uint32_t i=0;i<count;++i) {
                SpriteRecord record;
                record.originX=c.Int();record.originY=c.Int();
                record.bank=static_cast<uint8_t>(c.Num(1));
                c.Take(size_t(c.Num(1))*12);
                const uint32_t flags=c.Num(1);
                for(int slot=0;slot<8;++slot)if(flags&(1u<<slot))record.layers[slot]=ReadLayer(c);
                std::pair<int32_t,int32_t> pairs[5];
                for(auto& pair:pairs){pair.first=c.Int();pair.second=c.Int();}
                record.offsets={pairs[0],pairs[0],pairs[1],pairs[1],pairs[2],pairs[2],pairs[3],pairs[4]};
                for(int box=0;box<3;++box)c.Take(size_t(c.Num(2))*16);
                records.push_back(std::move(record));
            }
            return {std::move(records),c.Position()};
        } catch(const Error&) {
            continue;
        }
    }
    throw Error("No valid version-9 character frame table");
}

struct Operand {uint32_t kind=0,value=0;};
struct Expression {uint32_t opcode=0;bool comparison=false;Operand left,right,destination;};

inline std::vector<Expression> ReadExpression(Cursor& c) {
    std::vector<Expression> expressions;
    for(;;) {
        const uint32_t a=c.Num(1),b=c.Num(1),d=c.Num(1),flags=c.Num(1);
        Expression e;e.opcode=c.Num(1);e.comparison=(flags&1)!=0;
        Operand* operands[3]={&e.left,&e.right,&e.destination};
        const uint32_t kinds[3]={a,b,d};
        for(int i=0;i<3;++i){operands[i]->kind=kinds[i];operands[i]->value=c.Num(kinds[i]&1?1:4);}
        expressions.push_back(e);
        if(!(flags&2))return expressions;
    }
}
inline void SkipExpression(Cursor& c){ReadExpression(c);}

// Native variable 0x3a asks the move updater to advance within this tick.
// Only unconditional constant assignment is evaluated; live state is not guessed.
inline bool AdvancesImmediately(const std::vector<Expression>& expressions) {
    for(const auto& e:expressions)if(e.comparison)return false;
    bool result=false;
    for(const auto& e:expressions) {
        if(e.comparison || e.destination.kind!=1 || e.destination.value!=0x3a)continue;
        if(e.opcode==1 && (e.left.kind==0 || e.left.kind==0x24)) {
            float value;std::memcpy(&value,&e.left.value,4);
            result=value!=0;
        } else result=false;
    }
    return result;
}

inline void SkipCondition(Cursor& c) {
    c.Take(4);
    const uint32_t count=c.Num(2),flags=c.Num(1);
    for(uint32_t i=0;i<count+(flags&2?1u:0u);++i) {
        c.Take(3);c.Take(2);
        if(c.Num(1)&2)SkipExpression(c);
        c.Take(15);
    }
}

inline void SkipHit(Cursor& c) {
    c.Take(27);
    const uint32_t flags=c.Num(1);c.Take(1);
    for(int i=0;i<4;++i)if(flags&(1u<<i))SkipExpression(c);
    if(flags&16)c.Take(2);
}

inline uint32_t ReadAnimationTicks(Cursor& c,bool* advanceImmediately=nullptr) {
    std::optional<uint32_t> ticks;
    for(;;) {
        const uint32_t first=c.Num(1);c.Num(1);const uint32_t third=c.Num(1);
        std::vector<Expression> expressions;
        if(third&128)expressions=ReadExpression(c);
        const uint32_t duration=first&1?c.Num(2):1;
        if(!ticks) {
            ticks=duration;
            if(advanceImmediately)*advanceImmediately=AdvancesImmediately(expressions);
        }
        if(third&64)c.Take(1);
        const uint32_t payloads=c.Num(1);
        if(payloads&~7u)throw Error("Invalid FOIT animation frame payload");
        if(payloads&1)SkipHit(c);
        if(payloads&2) {
            for(;;) {
                c.Take(2);c.Take(4);c.Take(4);
                if(c.Num(1)&2)SkipExpression(c);
                if(!c.Num(1))break;
            }
        }
        if(payloads&4)c.Take(size_t(4)*c.Num(1));
        if(!c.Num(1))return *ticks;
        SkipCondition(c);
    }
}

struct MoveTable {
    std::vector<Timeline> animations;
    std::vector<std::string> names;
};

inline MoveTable ReadMoveTable(Cursor& c,size_t fileSize,size_t spriteCount,bool readChildren=false,bool validateSpriteReferences=true) {
    c.Take(1);
    const uint32_t count=c.Num(2);
    if(count>(fileSize-c.Position())/10)throw Error("Truncated FOIT animation table");
    MoveTable table;
    for(uint32_t i=0;i<count;++i)table.names.push_back(std::to_string(i));
    for(uint32_t i=0;i<count;++i) {
        const uint32_t flags=c.Num(1);
        if(flags&~15u)throw Error("Invalid FOIT animation flags");
        if(flags&12)c.Take(4);
        c.Take(1);
        if(flags&2)c.Take(size_t(4)*c.Num(1));
        const uint32_t transitions=c.Num(2),successor=c.Num(2);
        if(successor>=count)throw Error("Invalid FOIT animation successor");
        const uint32_t frames=c.Num(2);
        if(frames>(fileSize-c.Position())/11)throw Error("Truncated FOIT animation frames");
        Timeline animation;
        for(uint32_t f=0;f<frames;++f) {
            TimelineFrame frame;
            for(auto& sprite:frame.sprites)sprite=static_cast<uint16_t>(c.Num(2));
            if(validateSpriteReferences)for(auto sprite:frame.sprites)if(sprite>spriteCount)throw Error("Invalid FOIT sprite reference");
            frame.duration=ReadAnimationTicks(c,&frame.advanceImmediately);
            animation.push_back(frame);
        }
        if(c.Num(1)){SkipCondition(c);ReadAnimationTicks(c);}
        if(c.Num(1))SkipExpression(c);
        for(uint32_t t=0;t<transitions;++t) {
            if(c.Num(2)>=count)throw Error("Invalid FOIT animation link");
            SkipCondition(c);
        }
        table.animations.push_back(std::move(animation));
    }
    if(!readChildren)return table;
    c.Take(4);
    if(c.Num(1))c.Take(2);
    c.Take(18);
    const uint32_t children=c.Num(4);
    if(children>(fileSize-c.Position())/12)throw Error("Invalid FOIT child table");
    for(uint32_t i=0;i<children;++i) {
        const uint32_t data=c.Num(4);
        if(c.Num(4)!=0x4e535256 || c.Num(4)!=9 || data<c.Position())throw Error("Invalid FOIT child header");
        c.Take(data-c.Position());
        const uint32_t nameLength=c.Num(1);
        const uint8_t* name=c.Take(nameLength);
        if(!ValidUtf8(std::string_view(reinterpret_cast<const char*>(name),nameLength)))throw Error("Malformed FOIT child name encoding");
        c.Take(4);
        if(c.Num(1))throw Error("Unsupported FOIT child entity data");
        c.Take(size_t(5)*c.Num(1));
        c.Take(0xb1*4);
        const uint32_t expressions=c.Num(1);
        for(uint32_t bit:{1u,2u,4u})if(expressions&bit)SkipExpression(c);
        if(c.Num(1))throw Error("FOIT child has its own sprite table");
        ReadMoveTable(c,fileSize,65536,true,false);
    }
    for(uint32_t i=0;i<count;++i) {
        const uint32_t length=c.Num(1);
        std::string name(reinterpret_cast<const char*>(c.Take(length)),length);
        if(!ValidUtf8(name))throw Error("Malformed authored animation name encoding");
        table.names[i]=std::move(name);
    }
    return table;
}

// FOIT references are one-based; zero retains the prior pose. Same-tick
// records update the pose but add no timeline frame.
inline Timeline MapBodyTimeline(const Timeline& animation,uint32_t fallbackSprite=1) {
    uint32_t pose=fallbackSprite;
    Timeline result;
    for(const auto& frame:animation) {
        if(frame.sprites[1]>0)pose=frame.sprites[1]-1u;
        if(frame.advanceImmediately)continue;
        TimelineFrame mapped=frame;mapped.bodySprite=pose;
        result.push_back(mapped);
    }
    return result;
}

inline std::string AuthoredAnimationName(uint32_t id,const std::string& name) {
    std::string stripped=PythonStrip(name);
    return stripped.empty()?std::to_string(id):stripped;
}

// Art banks 4/6 come from art-pt and 5 from the main art archive.
using ArtBanks=std::map<int,std::optional<ArchiveEntry>>;

inline std::optional<std::string> FrameSupportReason(const SpriteRecord& record,const ArtBanks& banks) {
    const int bank=record.bank;
    if(bank<4 || bank>6)return "unsupported art bank "+std::to_string(bank);
    auto found=banks.find(bank);
    if(found==banks.end() || !found->second)return "required art bank "+std::to_string(bank)+" is unavailable";
    bool any=false;
    int64_t minX=0,minY=0,maxX=0,maxY=0;
    for(int slot=0;slot<2;++slot) {
        const auto& info=record.layers[slot];
        if(!info || info->tiles.empty())continue;
        if(info->cols>128 || info->rows>128)return std::string("exceeds the normal body layer dimension limit");
        const int64_t left=int64_t(record.offsets[slot].first)-record.originX,top=int64_t(record.offsets[slot].second)-record.originY;
        const int64_t right=left+info->cols*16,bottom=top+info->rows*16;
        if((std::min)(left,top)<-8192 || (std::max)(right,bottom)>8192)return std::string("has an out-of-bounds layer origin");
        if(!any){minX=left;minY=top;maxX=right;maxY=bottom;any=true;}
        else{minX=(std::min)(minX,left);minY=(std::min)(minY,top);maxX=(std::max)(maxX,right);maxY=(std::max)(maxY,bottom);}
    }
    if(!any)return std::string("has no normal body layer 0/1");
    if(maxX-minX>2048 || maxY-minY>2048)return std::string("exceeds the composed preview dimensions");
    return std::nullopt;
}

// ------------------------------------------------------------- Output

class OutputFile {
public:
    explicit OutputFile(const std::filesystem::path& path) {
        handle=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(handle==INVALID_HANDLE_VALUE)throw Error("Could not create "+path.filename().string()+" (Windows error "+std::to_string(GetLastError())+").");
        buffer.reserve(BufferSize);
    }
    ~OutputFile(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
    OutputFile(const OutputFile&)=delete;
    OutputFile& operator=(const OutputFile&)=delete;
    void Write(const void* data,size_t size) {
        auto bytes=static_cast<const uint8_t*>(data);
        position+=size;
        if(buffer.size()+size>BufferSize){Flush();if(size>=BufferSize){WriteRaw(bytes,size);return;}}
        buffer.insert(buffer.end(),bytes,bytes+size);
    }
    uint64_t Position() const {return position;}
    void Seek(uint64_t offset) {
        Flush();
        LARGE_INTEGER target;target.QuadPart=static_cast<LONGLONG>(offset);
        if(!SetFilePointerEx(handle,target,nullptr,FILE_BEGIN))throw Error("Could not seek the preview output.");
        position=offset;
    }
    void Commit() {
        Flush();
        if(!FlushFileBuffers(handle))throw Error("Could not flush the preview output to disk.");
        CloseHandle(handle);handle=INVALID_HANDLE_VALUE;
    }
private:
    static constexpr size_t BufferSize=1024*1024;
    void Flush(){if(!buffer.empty()){WriteRaw(buffer.data(),buffer.size());buffer.clear();}}
    void WriteRaw(const uint8_t* data,size_t size) {
        while(size) {
            const DWORD chunk=static_cast<DWORD>((std::min)(size,size_t(64)*1024*1024));
            DWORD written=0;
            if(!WriteFile(handle,data,chunk,&written,nullptr) || written!=chunk)throw Error("Could not write the preview output (Windows error "+std::to_string(GetLastError())+").");
            data+=chunk;size-=chunk;
        }
    }
    HANDLE handle=INVALID_HANDLE_VALUE;
    std::vector<uint8_t> buffer;
    uint64_t position=0;
};

// write_section_bytes(): enforces the per-character limit and hashes the section.
class SectionWriter {
public:
    explicit SectionWriter(OutputFile& target):out(target) {}
    void Write(const void* data,size_t size) {
        written+=size;
        if(written>MaxCharacterAsset)throw Error("Prepared character section exceeds 128 MiB");
        out.Write(data,size);hash.Update(data,size);
    }
    template<class T> void Put(T value){static_assert(std::is_trivially_copyable_v<T>);Write(&value,sizeof(value));}
    void Put(const std::vector<uint8_t>& bytes){Write(bytes.data(),bytes.size());}
    uint64_t Size() const {return written;}
    std::string HexDigest(){return hash.HexDigest();}
private:
    OutputFile& out;
    Sha256 hash;
    uint64_t written=0;
};

struct Options {
    std::function<void(const std::string&)> progress;
    const std::atomic<bool>* cancel=nullptr;
};
inline void CheckCancel(const Options& options){if(options.cancel && options.cancel->load())throw Cancelled();}

// build_character_section(): writes one SGPOSE6 section at the output's
// current position and returns its metadata.
inline nlohmann::ordered_json BuildCharacterSection(ArchiveSet& archives,const std::string& character,OutputFile& output,const Options& options={}) {
    const auto foitEntry=archives.First({"characters-foits.gfs","characters-foits-retail.gfs"},"characters/"+character+".foit");
    const auto foit=ArchiveSet::Read(foitEntry);
    const auto mainArt=archives.First({"characters-art.gfs","characters-art-retail.gfs"},"characters/"+character+".art");
    ArtBanks banks{{5,mainArt}};
    try {
        const auto pt=archives.First({"characters-art-pt.gfs","characters-art-pt-retail.gfs"},"characters/"+character+".art-pt");
        banks[4]=pt;banks[6]=pt;
    } catch(const Error&) {banks[4]=std::nullopt;banks[6]=std::nullopt;}
    const auto dds=ArchiveSet::Read(archives.First({"sprites.gfs","sprites-retail.gfs"},"sprites/"+character+"_1p.dds"));
    uint32_t ddsField=0;
    if(dds.size()>=20)std::memcpy(&ddsField,dds.data()+16,4);
    if(dds.size()<128 || std::memcmp(dds.data(),"DDS ",4)!=0 || ddsField!=16)throw Error("Unsupported palette DDS for "+character);
    const std::vector<uint8_t> palette(dds.begin()+128,dds.end());
    if(palette.size()<64 || palette.size()>16384 || palette.size()%64)throw Error("Unsupported palette data for "+character);

    auto [records,cursor]=ReadFrameTable(foit,mainArt.size);
    Cursor moveCursor(foit,cursor);
    const MoveTable moves=ReadMoveTable(moveCursor,foit.size(),records.size(),true);
    const auto& raw=moves.animations;
    const auto& names=moves.names;
    if(names.size()!=raw.size())throw Error("Malformed animation names for "+character);
    CheckCancel(options);

    std::optional<uint32_t> fallback;
    if(character=="cerebella" && records.size()>1 && !FrameSupportReason(records[1],banks))fallback=1;
    if(!fallback) {
        std::vector<size_t> preferred(raw.size());
        for(size_t i=0;i<preferred.size();++i)preferred[i]=i;
        auto isIdle=[&](size_t i) {
            std::string lower=names[i];
            for(auto& ch:lower)if(ch>='A' && ch<='Z')ch=static_cast<char>(ch-'A'+'a');
            return lower.find("idle")!=std::string::npos || lower.find("stand")!=std::string::npos || lower.find("wait")!=std::string::npos;
        };
        std::stable_sort(preferred.begin(),preferred.end(),[&](size_t a,size_t b){return isIdle(a) && !isIdle(b);});
        for(size_t id:preferred) {
            for(const auto& frame:raw[id]) {
                const int64_t sprite=int64_t(frame.sprites[1])-1;
                if(sprite>=0 && sprite<int64_t(records.size()) && !FrameSupportReason(records[size_t(sprite)],banks)){fallback=uint32_t(sprite);break;}
            }
            if(fallback)break;
        }
    }
    if(!fallback)for(size_t i=0;i<records.size();++i)if(!FrameSupportReason(records[i],banks)){fallback=uint32_t(i);break;}
    if(!fallback)throw Error("No supported normal body layer found for "+character);

    struct Animation {uint32_t id;std::string name;Timeline frames;};
    std::set<uint32_t> used{*fallback};
    std::vector<Animation> animations;
    auto unsupported=nlohmann::ordered_json::array();
    auto extraLayers=nlohmann::ordered_json::array();
    for(uint32_t id=0;id<raw.size();++id) {
        if(raw[id].empty()) {
            unsupported.push_back({{"id",id},{"name",names[id]},{"reason","empty timeline"}});
            continue;
        }
        Timeline animation=MapBodyTimeline(raw[id],*fallback);
        if(animation.empty()) {
            unsupported.push_back({{"id",id},{"name",names[id]},{"reason","no timed records after same-tick commands"}});
            continue;
        }
        std::optional<std::string> reason;
        std::map<uint32_t,std::set<int>> extraFrames;
        for(const auto& frame:animation) {
            const uint32_t sprite=frame.bodySprite;
            if(sprite>=records.size())throw Error("Invalid sprite reference in "+character+" animation "+std::to_string(id));
            const auto& record=records[sprite];
            std::set<int> slots;
            for(int slot=2;slot<8;++slot)if(record.layers[slot] && !record.layers[slot]->tiles.empty())slots.insert(slot);
            if(!slots.empty())extraFrames[sprite].insert(slots.begin(),slots.end());
            if(auto problem=FrameSupportReason(record,banks)){reason="sprite record "+std::to_string(sprite)+" "+*problem;break;}
            used.insert(sprite);
        }
        if(reason) {
            unsupported.push_back({{"id",id},{"name",names[id]},{"reason",*reason}});
        } else {
            animations.push_back({id,AuthoredAnimationName(id,names[id]),std::move(animation)});
            if(!extraFrames.empty()) {
                auto spriteLayers=nlohmann::ordered_json::array();
                for(const auto& [sprite,slots]:extraFrames)spriteLayers.push_back({{"sprite",sprite},{"layers",slots}});
                extraLayers.push_back({{"id",id},{"name",names[id]},{"spriteLayers",spriteLayers}});
            }
        }
    }

    // Validate every stored layer against its bank before writing (stored_layer()).
    struct StoredLayer {uint32_t slot;int32_t x,y;uint16_t cols,rows,flags;const std::vector<uint16_t>* tiles;uint64_t offset;std::array<uint32_t,3> sizes;};
    struct Decoded {uint32_t id;int32_t ox,oy;int bank;std::vector<StoredLayer> layers;};
    std::vector<Decoded> decoded;
    for(uint32_t spriteId:used) {
        const auto& record=records[spriteId];
        const auto bank=banks.find(record.bank);
        if(bank==banks.end() || !bank->second)throw Error("Required art bank is unavailable for "+character+" sprite "+std::to_string(spriteId));
        const uint64_t artSize=bank->second->size;
        Decoded entry{spriteId,record.originX,record.originY,record.bank,{}};
        for(uint32_t slot=0;slot<2;++slot) {
            const auto& info=record.layers[slot];
            if(!info || info->tiles.empty())continue;
            uint64_t offset=info->offset;
            if(offset>artSize)throw Error("Sprite layer art offset is outside its bank");
            for(uint32_t size:info->sizes) {
                if(size==0 || size>artSize-offset)throw Error("Sprite layer channel is outside its art bank");
                offset+=size;
            }
            const uint64_t lw=uint64_t(info->cols)*16,lh=uint64_t(info->rows)*16;
            if(lw>2048 || lh>2048 || lw*lh*3>16*1024*1024)throw Error("Oversized sprite layer");
            entry.layers.push_back({slot,record.offsets[slot].first,record.offsets[slot].second,info->cols,info->rows,
                static_cast<uint16_t>(info->flags&64),&info->tiles,info->offset,info->sizes});
        }
        if(entry.layers.empty())throw Error("Sprite "+std::to_string(spriteId)+" has no supported normal body layer");
        decoded.push_back(std::move(entry));
    }

    std::map<int,std::unique_ptr<EntryReader>> readers;
    auto reader=[&](int bank)->EntryReader& {
        auto& slot=readers[bank];
        if(!slot)slot=std::make_unique<EntryReader>(*banks.at(bank));
        return *slot;
    };

    SectionWriter out(output);
    out.Write("SGPOSE6\0",8);
    out.Put<uint32_t>(static_cast<uint32_t>(palette.size()));out.Put<uint32_t>(*fallback);
    out.Put<uint32_t>(static_cast<uint32_t>(decoded.size()));out.Put<uint32_t>(static_cast<uint32_t>(animations.size()));
    out.Put(palette);
    std::vector<uint8_t> channel;
    for(const auto& sprite:decoded) {
        CheckCancel(options);
        out.Put<uint32_t>(sprite.id);out.Put<int32_t>(sprite.ox);out.Put<int32_t>(sprite.oy);out.Put<uint32_t>(static_cast<uint32_t>(sprite.layers.size()));
        for(const auto& layer:sprite.layers) {
            out.Put<uint32_t>(layer.slot);out.Put<int32_t>(layer.x);out.Put<int32_t>(layer.y);
            out.Put<uint16_t>(layer.cols);out.Put<uint16_t>(layer.rows);out.Put<uint16_t>(layer.flags);
            out.Put<uint16_t>(static_cast<uint16_t>(layer.tiles->size()));
            for(uint32_t size:layer.sizes)out.Put<uint32_t>(size);
            out.Write(layer.tiles->data(),layer.tiles->size()*sizeof(uint16_t));
            uint64_t offset=layer.offset;
            for(uint32_t size:layer.sizes) {
                reader(sprite.bank).Read(offset,channel,size);
                out.Put(channel);offset+=size;
            }
        }
    }
    uint64_t timelineFrames=0;
    for(const auto& animation:animations) {
        if(animation.name.empty() || animation.name.size()>1024)throw Error("Animation name exceeds supported size");
        out.Put<uint32_t>(animation.id);out.Put<uint32_t>(static_cast<uint32_t>(animation.name.size()));
        out.Write(animation.name.data(),animation.name.size());
        out.Put<uint32_t>(static_cast<uint32_t>(animation.frames.size()));
        for(const auto& frame:animation.frames) {
            if(frame.duration<1 || frame.duration>65535)throw Error("Invalid authored frame duration");
            out.Put<uint16_t>(static_cast<uint16_t>(frame.bodySprite));out.Put<uint16_t>(frame.sprites[1]);
            out.Put<uint16_t>(frame.sprites[2]);out.Put<uint16_t>(static_cast<uint16_t>(frame.duration));
        }
        timelineFrames+=animation.frames.size();
    }
    uint64_t sameTick=0;
    for(const auto& animation:raw)for(const auto& frame:animation)sameTick+=frame.advanceImmediately;

    nlohmann::ordered_json info;
    info["character"]=character;
    info["fallbackSprite"]=*fallback;
    info["spriteRecords"]=decoded.size();
    info["animations"]=animations.size();
    info["timelineFrames"]=timelineFrames;
    info["paletteBytes"]=palette.size();
    info["bytes"]=out.Size();
    info["sha256"]=out.HexDigest();
    info["foitSha256"]=Sha256::Of(foit.data(),foit.size());
    info["timelineMapping"]="one-based references; unconditional constant advance variable 0x3a consumes no tick";
    info["sameTickRecordsOmitted"]=sameTick;
    info["unsupportedAnimations"]=std::move(unsupported);
    info["animationsWithAdditionalUnpreviewedLayers"]=std::move(extraLayers);
    return info;
}

inline std::vector<uint8_t> BundleIndex(const std::vector<std::pair<std::string,uint64_t>>& sections) {
    if(sections.empty() || sections.size()>18)throw Error("Combined preview must contain 1 to 18 characters");
    uint64_t offset=16;
    for(const auto& [name,size]:sections)offset+=2+name.size()+16;
    std::vector<uint8_t> index;
    auto put=[&](const void* data,size_t size){auto bytes=static_cast<const uint8_t*>(data);index.insert(index.end(),bytes,bytes+size);};
    put("SGMULT1\0",8);
    const uint32_t version=1,count=static_cast<uint32_t>(sections.size());
    put(&version,4);put(&count,4);
    std::set<std::string> seen;
    for(const auto& [name,size]:sections) {
        std::string folded=name;for(auto& ch:folded)ch=static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if(name.empty() || name.size()>64 || !seen.insert(folded).second)throw Error("Invalid or duplicate character name in preview bundle");
        if(size<24 || size>MaxCharacterAsset)throw Error("Invalid character section size");
        const uint16_t length=static_cast<uint16_t>(name.size());
        put(&length,2);put(name.data(),name.size());put(&offset,8);put(&size,8);
        offset+=size;
    }
    if(offset>MaxBundle)throw Error("Combined preview asset exceeds 4 GiB");
    return index;
}

// read_bundle_index() validation plus the SHA-256 of the finished file.
inline std::string VerifyBundle(const std::filesystem::path& path,const Options& options={}) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    if(!f)throw Error("Could not reopen the prepared preview asset.");
    const uint64_t fileSize=static_cast<uint64_t>(f.tellg());
    if(fileSize>MaxBundle)throw Error("Combined preview asset exceeds 4 GiB");
    f.seekg(0);
    auto readExact=[&](void* data,size_t size){f.read(static_cast<char*>(data),static_cast<std::streamsize>(size));return static_cast<size_t>(f.gcount())==size;};
    char magic[8];uint32_t version=0,count=0;
    if(!readExact(magic,8) || !readExact(&version,4) || !readExact(&count,4))throw Error("Truncated combined preview index");
    if(std::memcmp(magic,"SGMULT1\0",8)!=0 || version!=1 || count<1 || count>18)throw Error("Unsupported combined preview index");
    struct Section {uint64_t offset,size;};
    std::vector<Section> sections;std::set<std::string> names;
    for(uint32_t i=0;i<count;++i) {
        uint16_t length=0;
        if(!readExact(&length,2))throw Error("Truncated combined preview name length");
        if(length<1 || length>64)throw Error("Invalid combined preview character name");
        std::string name(length,'\0');uint64_t offset=0,size=0;
        if(!readExact(name.data(),length) || !readExact(&offset,8) || !readExact(&size,8))throw Error("Truncated combined preview index entry");
        if(!ValidUtf8(name))throw Error("Invalid combined preview character name encoding");
        for(auto& ch:name)ch=static_cast<char>(tolower(static_cast<unsigned char>(ch)));
        if(!names.insert(name).second || size<24 || size>MaxCharacterAsset)throw Error("Invalid or duplicate combined preview section");
        sections.push_back({offset,size});
    }
    uint64_t end=static_cast<uint64_t>(f.tellg());
    std::sort(sections.begin(),sections.end(),[](const Section& a,const Section& b){return a.offset<b.offset;});
    for(const auto& section:sections) {
        if(section.offset!=end || section.size>fileSize-section.offset)throw Error("Invalid combined preview section bounds");
        end=section.offset+section.size;
    }
    if(end!=fileSize)throw Error("Truncated or trailing combined preview data");
    f.clear();f.seekg(0);
    Sha256 hash;std::vector<char> block(1024*1024);
    while(f) {
        CheckCancel(options);
        f.read(block.data(),static_cast<std::streamsize>(block.size()));
        hash.Update(block.data(),static_cast<size_t>(f.gcount()));
    }
    return hash.HexDigest();
}

inline std::filesystem::path TemporaryPath(const std::filesystem::path& folder,const char* prefix) {
    static std::atomic<unsigned> counter{0};
    return folder/(std::string(prefix)+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+std::to_string(counter++)+".tmp");
}

inline void ReplaceFile(const std::filesystem::path& from,const std::filesystem::path& to) {
    if(!MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw Error("Could not replace "+to.filename().string()+" (Windows error "+std::to_string(GetLastError())+"). Close anything using it and try again.");
}

struct TemporaryFile {
    std::filesystem::path path;
    ~TemporaryFile(){if(!path.empty()){std::error_code ec;std::filesystem::remove(path,ec);}}
};

// main(): prepare sprite-preview.bin and sprite-preview.json in outputDirectory.
inline std::string Prepare(const std::filesystem::path& gameDirectory,const std::filesystem::path& outputDirectory,const Options& options={}) {
    const auto folder=gameDirectory/"data01";
    std::error_code ec;
    if(!std::filesystem::is_directory(folder,ec))throw Error("GAME_DIRECTORY must contain a data01 folder");
    std::filesystem::create_directories(outputDirectory,ec);
    if(ec)throw Error("Could not create the preview output folder.");

    nlohmann::ordered_json metadata;
    metadata["format"]="SGMULT1";
    metadata["characters"]=nlohmann::ordered_json::array();
    metadata["supportedBanks"]={4,5,6};
    metadata["supportedLayers"]={0,1};
    metadata["payload"]="local version-9 FOIT timelines and original RLE sprite channels";
    metadata["unsupportedEffects"]="overlays, lighting, rainbow, redirects, transformations and super visuals";

    ArchiveSet archives(folder);
    std::vector<std::pair<std::string,uint64_t>> sections;
    for(const auto& character:PlayableCharacters)sections.push_back({character.display,24});
    const size_t indexSize=BundleIndex(sections).size();

    TemporaryFile bundle{TemporaryPath(outputDirectory,".sprite-preview-")};
    {
        OutputFile output(bundle.path);
        output.Write(std::vector<uint8_t>(indexSize).data(),indexSize);
        for(size_t i=0;i<PlayableCharacters.size();++i) {
            CheckCancel(options);
            const auto& character=PlayableCharacters[i];
            if(options.progress)options.progress("Preparing "+std::string(character.display)+" ("+std::to_string(i+1)+"/"+std::to_string(PlayableCharacters.size())+")...");
            auto info=BuildCharacterSection(archives,character.asset,output,options);
            info["character"]=character.display;
            sections[i].second=info["bytes"].get<uint64_t>();
            metadata["characters"].push_back(std::move(info));
        }
        const auto index=BundleIndex(sections);
        if(index.size()!=indexSize)throw Error("Combined preview index size changed while writing.");
        output.Seek(0);output.Write(index.data(),index.size());
        output.Commit();
    }
    if(options.progress)options.progress("Verifying the combined preview asset...");
    metadata["sha256"]=VerifyBundle(bundle.path,options);
    CheckCancel(options);
    const auto binaryPath=outputDirectory/"sprite-preview.bin";
    ReplaceFile(bundle.path,binaryPath);
    bundle.path.clear();

    TemporaryFile json{TemporaryPath(outputDirectory,".sprite-preview-meta-")};
    {
        // Python writes this in Windows text mode, so lines end in CRLF.
        std::string text;
        for(char ch:metadata.dump(2,' ',true)){if(ch=='\n')text.push_back('\r');text.push_back(ch);}
        OutputFile output(json.path);
        output.Write(text.data(),text.size());
        output.Commit();
    }
    ReplaceFile(json.path,outputDirectory/"sprite-preview.json");
    json.path.clear();
    return "Prepared local preview for "+std::to_string(PlayableCharacters.size())+" playable characters: "+binaryPath.string();
}

}  // namespace SpritePreviewPreparation
