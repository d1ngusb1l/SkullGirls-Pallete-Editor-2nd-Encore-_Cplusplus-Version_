#include "Data/StandaloneSession.h"
#include <map>
#include <vector>
#include <iostream>

int main() {try {
    using namespace StandaloneSession;
    std::map<uint32_t,unsigned char> memory;unsigned reads=0;bool transition=false;
    auto put=[&](uint32_t address,const void* bytes,size_t count){const auto* data=(const unsigned char*)bytes;for(size_t i=0;i<count;++i)memory[address+(uint32_t)i]=data[i];};
    auto word=[&](uint32_t address,uint32_t value){put(address,&value,4);};
    constexpr uint32_t base=0x400000,root=0x1000000;
    word(base+0x85ea4c,root);word(root+0x168,4);
    for(unsigned i=0;i<6;++i) {
        const uint32_t actor=0x2000000+i*0x1000;
        word(root+0x5e8+4*i,actor);
        std::array<unsigned char,0x24> data{};std::memcpy(data.data(),i<3?"Annie":"Beowulf",i<3?6:8);
        const uint32_t palette=0x3000000+i*0x1000;std::memcpy(data.data()+0x18,&palette,4);data[0x20]=i;
        put(actor+0x310,data.data(),data.size());
    }
    auto read=[&](uint32_t address,void* out,size_t count) {
        ++reads;if(transition && reads==10)word(base+0x85ea4c,root+0x1000);
        auto* bytes=(unsigned char*)out;
        for(size_t i=0;i<count;++i){auto found=memory.find(address+(uint32_t)i);if(found==memory.end())throw std::runtime_error("Unreadable memory");bytes[i]=found->second;}
    };
    auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    const auto first=Capture(base,read);
    check(reads==10,"Six-fighter snapshot used more than ten remote reads");
    check(first.match && first.fighters[0].name=="Annie" && first.fighters[5].name=="Beowulf" && first.fighters[5].number==5,"Snapshot read wrong actor fields");
    auto changed=first;changed.fighters[0].number=20;check(first.SameMatch(changed),"Palette number reset match identity");
    changed=first;changed.fighters[3].actor+=4;check(!first.SameMatch(changed),"Actor replacement retained session identity");
    changed=first;changed.fighters[0].palette+=4;check(!first.SameMatch(changed),"Palette object replacement retained session identity");
    reads=0;transition=true;bool rejected=false;try{Capture(base,read);}catch(...){rejected=true;}check(rejected,"Root transition during snapshot was accepted");
    transition=false;word(base+0x85ea4c,root);word(root+0x168,0);reads=0;
    check(!Capture(base,read).match && reads==2,"Out-of-match snapshot read actors");
    word(root+0x168,4);memory.erase(0x2000000+0x310);rejected=false;try{Capture(base,read);}catch(...){rejected=true;}check(rejected,"Unreadable actor accepted");
    std::cout<<"Standalone snapshot checks passed: mirrors, palette switching, actor replacement, transitions, unreadable memory, and ten-read bound.\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
