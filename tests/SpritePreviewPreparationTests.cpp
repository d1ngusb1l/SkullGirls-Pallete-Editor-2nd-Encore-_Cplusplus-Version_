// Native counterparts of tests/SpriteTimelinePreparationTests.py for the
// in-DLL preview preparation. End-to-end parity with the Python reference is
// checked with tools/PrepareSpritePreview against a local game install.
#include "../DllEditor/PalleteEditor/UI/SpritePreviewPreparation.h"
#include <cstdio>
#include <cstdlib>

using namespace SpritePreviewPreparation;

static int failures=0;
#define CHECK(...) do{if(!(__VA_ARGS__)){std::fprintf(stderr,"%s:%d: CHECK(%s) failed\n",__FILE__,__LINE__,#__VA_ARGS__);++failures;}}while(0)
template<class F> static bool Throws(F&& f){try{f();}catch(const Error&){return true;}return false;}

static TimelineFrame Frame(uint16_t sprite,uint32_t duration,bool advance=false) {
    TimelineFrame frame;frame.sprites={0,sprite,0};frame.duration=duration;frame.advanceImmediately=advance;return frame;
}

static void Sha256Vectors() {
    CHECK(Sha256::Of("",0)=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256::Of("abc",3)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const std::string twoBlocks="abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(Sha256::Of(twoBlocks.data(),twoBlocks.size())=="248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    Sha256 streamed;const std::string million(1000000,'a');
    for(size_t i=0;i<million.size();i+=4097)streamed.Update(million.data()+i,(std::min)(size_t(4097),million.size()-i));
    CHECK(streamed.HexDigest()=="cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

static void PythonTextSemantics() {
    CHECK(ValidUtf8("Idle") && ValidUtf8("\xC3\xA9") && ValidUtf8("\xF0\x9F\x98\x80"));
    CHECK(!ValidUtf8("\xC0\xAF"));          // overlong
    CHECK(!ValidUtf8("\xED\xA0\x80"));      // surrogate
    CHECK(!ValidUtf8("\xF4\x90\x80\x80"));  // above U+10FFFF
    CHECK(!ValidUtf8("\xE2\x82"));          // truncated
    CHECK(AuthoredAnimationName(42,"  Idle  ")=="Idle");
    CHECK(AuthoredAnimationName(42,"")=="42");
    CHECK(AuthoredAnimationName(7,"\x1f\t\xC2\xA0 \xE3\x80\x80")=="7");
    CHECK(AuthoredAnimationName(7,"\xC2\xA0Stand\xE2\x80\x83")=="Stand");
}

static void Timelines() {
    // Slot one is the body sprite; zero holds the prior pose.
    auto mapped=MapBodyTimeline({Frame(7,4),Frame(0,1)});
    CHECK(mapped.size()==2 && mapped[0].bodySprite==6 && mapped[1].bodySprite==6);
    CHECK(mapped[0].duration==4 && mapped[1].duration==1);
    // One-based references include the first record.
    mapped=MapBodyTimeline({Frame(1,2),Frame(3,4)});
    CHECK(mapped.size()==2 && mapped[0].bodySprite==0 && mapped[1].bodySprite==2);
    // Same-tick commands update the pose without adding a hold.
    mapped=MapBodyTimeline({Frame(8,1,true),Frame(0,4),Frame(9,4)});
    CHECK(mapped.size()==2 && mapped[0].bodySprite==7 && mapped[0].duration==4 && mapped[1].bodySprite==8);
    // Leading empty references keep the fallback pose.
    mapped=MapBodyTimeline({Frame(0,1)},5);
    CHECK(mapped.size()==1 && mapped[0].bodySprite==5);
}

static void AdvanceFlag() {
    uint32_t one;const float value=1;std::memcpy(&one,&value,4);
    Expression node;node.opcode=1;node.left={0,one};node.destination={1,0x3a};
    Expression comparison=node;comparison.comparison=true;
    Expression otherTarget=node;otherTarget.destination={1,0x3c};
    Expression zero=node;zero.left={0,0};
    CHECK(AdvancesImmediately({node}));
    CHECK(!AdvancesImmediately({comparison}));
    CHECK(!AdvancesImmediately({comparison,node}));
    CHECK(!AdvancesImmediately({otherTarget}));
    CHECK(!AdvancesImmediately({node,zero}));

    // Serialized: third byte 128 carries an expression assigning 1.0f to 0x3a.
    std::vector<uint8_t> bytes={0,0,128, 0,0,1,0,1};
    const float f1=1,f0=0;uint8_t raw[4];
    std::memcpy(raw,&f1,4);bytes.insert(bytes.end(),raw,raw+4);
    std::memcpy(raw,&f0,4);bytes.insert(bytes.end(),raw,raw+4);
    bytes.insert(bytes.end(),{0x3a,0,0});
    Cursor c(bytes);bool advance=false;
    CHECK(ReadAnimationTicks(c,&advance)==1 && advance);

    std::vector<uint8_t> absent={0,0,0,0,0};
    Cursor d(absent);
    CHECK(ReadAnimationTicks(d)==1);
    std::vector<uint8_t> badPayload={0,0,0,8};
    Cursor e(badPayload);
    CHECK(Throws([&]{ReadAnimationTicks(e);}));
}

static void SupportReasons() {
    SpriteRecord record;record.bank=5;record.originX=100;record.originY=200;
    LayerInfo layer;layer.cols=2;layer.rows=2;layer.tiles={0};layer.sizes={1,1,1};
    record.layers[0]=layer;record.offsets[0]={80,160};
    ArtBanks banks{{5,ArchiveEntry{}},{4,std::nullopt},{6,std::nullopt}};
    CHECK(!FrameSupportReason(record,banks));
    record.offsets[0]={10000,160};
    auto reason=FrameSupportReason(record,banks);
    CHECK(reason && reason->find("origin")!=std::string::npos);
    record.offsets[0]={80,160};record.bank=4;
    reason=FrameSupportReason(record,banks);
    CHECK(reason && *reason=="required art bank 4 is unavailable");
    record.bank=3;
    CHECK(*FrameSupportReason(record,banks)=="unsupported art bank 3");
    record.bank=5;record.layers[0]->tiles.clear();
    CHECK(*FrameSupportReason(record,banks)=="has no normal body layer 0/1");
}

static void Layers() {
    // 2x2 tiles, flags 40|16 (mask present), mask selects tiles 0 and 3.
    std::vector<uint8_t> bytes={4,0,2,0,2,0,2,0,56,0x09, 7,0,0,0, 1,0,0,0,2,0,0,0,3,0,0,0};
    Cursor c(bytes);
    const auto info=ReadLayer(c);
    CHECK(info.cols==2 && info.rows==2 && info.tiles==std::vector<uint16_t>({0,3}));
    CHECK(info.offset==7 && info.sizes==std::array<uint32_t,3>({1,2,3}));
    auto wrongCount=bytes;wrongCount[6]=3;
    Cursor d(wrongCount);
    CHECK(Throws([&]{ReadLayer(d);}));
    auto missingFlags=bytes;missingFlags[8]=16;
    Cursor e(missingFlags);
    CHECK(Throws([&]{ReadLayer(e);}));
}

static std::filesystem::path TestFolder() {
    wchar_t buffer[MAX_PATH];GetTempPathW(MAX_PATH,buffer);
    auto folder=std::filesystem::path(buffer)/("sgpe-prep-test-"+std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    return folder;
}

static void WriteArchive(const std::filesystem::path& path,uint32_t dataOffsetOverride=0,bool duplicate=false) {
    const std::string name="characters/test.foit",payload="local-data";
    std::vector<uint8_t> table;
    auto bigEndian=[&](uint64_t v,int bytes){for(int i=bytes-1;i>=0;--i)table.push_back(uint8_t(v>>(8*i)));};
    const int count=duplicate?2:1;
    for(int i=0;i<count;++i){bigEndian(name.size(),8);table.insert(table.end(),name.begin(),name.end());bigEndian(payload.size(),8);bigEndian(0,4);}
    std::vector<uint8_t> header(51);
    const uint32_t dataOffset=dataOffsetOverride?dataOffsetOverride:uint32_t(51+table.size());
    for(int i=0;i<4;++i)header[i]=uint8_t(dataOffset>>(24-8*i));
    header[50]=uint8_t(count);
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(header.data()),header.size());
    out.write(reinterpret_cast<const char*>(table.data()),table.size());
    for(int i=0;i<count;++i)out.write(payload.data(),payload.size());
}

static void Archives() {
    const auto folder=TestFolder();
    WriteArchive(folder/"good.gfs");
    WriteArchive(folder/"bad-offset.gfs",50);
    WriteArchive(folder/"duplicate.gfs",0,true);
    ArchiveSet archives(folder);
    const auto entry=archives.First({"missing.gfs","bad-offset.gfs","duplicate.gfs","good.gfs"},"characters/test.foit");
    CHECK(entry.archive.filename()=="good.gfs");
    const auto data=ArchiveSet::Read(entry);
    CHECK(std::string(data.begin(),data.end())=="local-data");
    CHECK(Throws([&]{archives.First({"good.gfs"},"characters/other.foit");}));
    CHECK(Throws([&]{ArchiveIndex::Load(folder/"bad-offset.gfs");}));
    CHECK(Throws([&]{ArchiveIndex::Load(folder/"duplicate.gfs");}));
    std::error_code ec;std::filesystem::remove_all(folder,ec);
}

static void BundleIndexes() {
    const auto index=BundleIndex({{"Filia",24},{"Cerebella",24}});
    CHECK(index.size()==16+(2+5+16)+(2+9+16));
    uint64_t secondOffset=0;std::memcpy(&secondOffset,index.data()+16+2+5+16+2+9,8);
    CHECK(secondOffset==index.size()+24);
    CHECK(Throws([&]{BundleIndex({{"Filia",24},{"filia",24}});}));
    CHECK(Throws([&]{BundleIndex({{"Filia",23}});}));
    CHECK(Throws([&]{BundleIndex({});}));

    const auto folder=TestFolder();
    const auto path=folder/"bundle.bin";
    auto write=[&](const std::vector<uint8_t>& bytes){std::ofstream out(path,std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());};
    auto bundle=index;bundle.resize(index.size()+48);
    write(bundle);
    CHECK(VerifyBundle(path).size()==64);
    auto malformed=bundle;const uint64_t one=1;std::memcpy(malformed.data()+16+2+5,&one,8);
    write(malformed);
    CHECK(Throws([&]{VerifyBundle(path);}));
    auto trailing=bundle;trailing.push_back(0);
    write(trailing);
    CHECK(Throws([&]{VerifyBundle(path);}));
    std::error_code ec;std::filesystem::remove_all(folder,ec);
}

// With a game directory: a cancelled run throws Cancelled, leaves no temporary
// files and keeps an existing bundle untouched.
static void Cancellation(const std::filesystem::path& game) {
    CHECK(Throws([&]{Prepare(TestFolder()/"no-game",TestFolder());}));
    const auto folder=TestFolder();
    { std::ofstream existing(folder/"sprite-preview.bin",std::ios::binary); existing<<"previous"; }
    // 1: before the first section, 2: mid-bundle, 19: during final verification.
    for(int checks:{1,2,19}) {
        std::atomic<bool> cancel{false};int calls=0;
        Options options;options.cancel=&cancel;
        options.progress=[&](const std::string&){if(++calls>=checks)cancel=true;};
        bool cancelled=false;
        try{Prepare(game,folder,options);}catch(const Cancelled&){cancelled=true;}
        CHECK(cancelled);
    }
    size_t files=0;
    for(const auto& entry:std::filesystem::directory_iterator(folder)){++files;CHECK(entry.path().filename()=="sprite-preview.bin");}
    CHECK(files==1);
    std::ifstream existing(folder/"sprite-preview.bin");std::string text;existing>>text;
    CHECK(text=="previous");
    std::error_code ec;std::filesystem::remove_all(folder,ec);
}

int main(int argc,char** argv) {
    if(argc>1)Cancellation(argv[1]);
    Sha256Vectors();
    PythonTextSemantics();
    Timelines();
    AdvanceFlag();
    SupportReasons();
    Layers();
    Archives();
    BundleIndexes();
    if(failures){std::fprintf(stderr,"%d check(s) failed\n",failures);return 1;}
    std::puts("SpritePreviewPreparationTests passed");
    return 0;
}
