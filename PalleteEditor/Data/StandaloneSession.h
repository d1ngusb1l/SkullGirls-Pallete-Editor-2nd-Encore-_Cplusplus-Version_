#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace StandaloneSession {
struct Fighter {
    uint32_t actor=0,palette=0;
    unsigned number=0;
    std::string name;
};
struct Snapshot {
    uint32_t root=0;
    bool match=false;
    std::array<Fighter,6> fighters;
    bool SameMatch(const Snapshot& other) const {
        if(root!=other.root || match!=other.match)return false;
        for(size_t i=0;i<fighters.size();++i)
            if(fighters[i].actor!=other.fighters[i].actor || fighters[i].palette!=other.fighters[i].palette || fighters[i].name!=other.fighters[i].name)return false;
        return true;
    }
};
// Read each actor once, including its name, palette pointer and selected number.
// A second root read rejects a match transition during the snapshot.
template<class Reader> Snapshot Capture(uint32_t base,Reader read) {
    auto word=[&](uint32_t address){uint32_t value=0;read(address,&value,sizeof(value));return value;};
    Snapshot result;result.root=word(base+0x85ea4c);
    if(!result.root || word(result.root+0x168)!=4)return result;
    result.match=true;
    std::array<uint32_t,6> actors{};read(result.root+0x5e8,actors.data(),sizeof(actors));
    for(size_t i=0;i<actors.size();++i) {
        auto& fighter=result.fighters[i];fighter.actor=actors[i];if(!fighter.actor)continue;
        std::array<unsigned char,0x24> data{};read(fighter.actor+0x310,data.data(),data.size());
        // Names occupy the first 0x18 bytes; palette pointer starts at +0x328.
        size_t length=0;while(length<0x18 && data[length])++length;
        if(!length || length==0x18)throw std::runtime_error("Invalid fighter name in match snapshot.");
        fighter.name.assign(reinterpret_cast<const char*>(data.data()),length);
        std::memcpy(&fighter.palette,data.data()+0x18,4);fighter.number=data[0x20];
        if(!fighter.palette)throw std::runtime_error("Fighter palette is not ready.");
    }
    if(word(base+0x85ea4c)!=result.root)throw std::runtime_error("Match changed during snapshot.");
    return result;
}
}
