#pragma once
#include "PaletteDocument.h"
#include <array>
#include <cstring>
namespace PaletteData {
struct RedirectRecord {
    std::array<unsigned char,44> bytes{};
    int conditionRule=-1;
    int conditionRange=0;
    bool trail=false;
    bool outline=false,outlineStatic=false;
};
inline uint32_t RedirectWord(const unsigned char* bytes) {
    return uint32_t(bytes[0]) | uint32_t(bytes[1])<<8 | uint32_t(bytes[2])<<16 | uint32_t(bytes[3])<<24;
}
inline void RedirectPut(unsigned char* bytes,uint32_t value) {
    for(int i=0;i<4;++i)bytes[i]=static_cast<unsigned char>(value>>(8*i));
}
// Color fills: the fighter's palette texture has 256 gradient rows but sprites only reference
// rows below the palette's band count. Each fill gets one of those spare rows, counted down from
// 255 in rule order (disabled rules included, so enabling a rule never moves another fill), and
// becomes an ordinary redirect "band -> spare row". The DLL paints the fill colors into that row.
struct FillRow { int rule=-1,band=0,row=0; };
template<class Rules,class Visitor>
inline void VisitFillRows(const Rules& rules,int bandCount,Visitor visit) {
    int next=255;
    for(int i=0;i<(int)rules.size();++i)for(const auto& fill:rules[i].fills) {
        if(bandCount<1 || bandCount>256 || next<bandCount)throw std::runtime_error("Too many color fills: this palette has "+std::to_string(bandCount>=1 && bandCount<=256?256-bandCount:0)+" spare color rows.");
        visit(FillRow{i,fill.first,next--});
    }
}

// Expand only the render-time records. Saved overlay assignments use real bands.
inline Overlay RenderOverlay(const Document& document,int slot) {
    auto result=(slot==1?document.overlay:document.secondOverlay).value();
    VisitFillRows(document.transformations,(int)document.groupSizes.size(),[&](FillRow row) {
        const auto& shaders=document.transformations[row.rule].fillShaders;
        auto it=shaders.find(row.band);
        if(it!=shaders.end() && it->second==slot)result.bands.insert(row.row);
    });
    return result;
}
inline std::vector<FillRow> AssignFillRows(const std::vector<Transformation>& rules,int bandCount) {
    std::vector<FillRow> result;
    VisitFillRows(rules,bandCount,[&](FillRow row){result.push_back(row);});
    return result;
}
// Native records first, then static links, then disjoint conditional rules.
// A static assignment replaces only its shades, preserving all other native bytes.
// bandCount is required when rules carry fills; includeFills=false leaves fills out of the
// native table (the standalone editor cannot paint spare rows, so it never redirects to them).
inline std::vector<RedirectRecord> BuildRedirectPlan(const std::vector<unsigned char>& native,const Links& links,int mask,const std::vector<Transformation>& rules,int bandCount=0,bool includeFills=true) {
    ValidateRuleConflicts(rules);
    if(native.size()%44 || native.size()>44*1024)throw std::runtime_error("Unsupported native color-link vector.");
    if(mask<1 || mask>255)throw std::runtime_error("Invalid static shade mask.");
    std::vector<RedirectRecord> result;
    for(size_t i=0;i<native.size();i+=44) {
        RedirectRecord record;std::copy_n(native.begin()+i,44,record.bytes.begin());
        if(links.count((int)RedirectWord(record.bytes.data())))record.bytes[8]&=static_cast<unsigned char>(~mask);
        if(record.bytes[8])result.push_back(record);
    }
    auto append=[&](int source,int destination,int shades,int condition,int range=0) {
        RedirectRecord record;RedirectPut(record.bytes.data(),source);RedirectPut(record.bytes.data()+4,destination);
        record.bytes[8]=static_cast<unsigned char>(shades);RedirectPut(record.bytes.data()+40,15);record.conditionRule=condition;
        record.conditionRange=range;result.push_back(record);
    };
    for(const auto& link:links)append(link.first,link.second,mask,-1);
    const auto fillRows=includeFills?AssignFillRows(rules,bandCount):std::vector<FillRow>{};
    for(int i=0;i<(int)rules.size();++i) {
        const auto& rule=rules[i];if(!rule.enabled || rule.previewMode==1)continue;
        const auto move=FindCharacterMove(RuleMoveId(rule));
        const int rangeCount=move?(int)move->ranges.size():1;
        for(int range=0;range<rangeCount;++range) {
            // A zero shade mask evaluates the predicate without redirecting any color.
            // Keep a separate graph per range, as native teardown owns each record.
            if((rule.trail || rule.outline) && includeFills) {
                append(0,0,0,rule.previewMode==0?i:-1,range);
                result.back().trail=rule.trail;result.back().outline=rule.outline;result.back().outlineStatic=rule.outlineStatic;
            }
            for(const auto& link:rule.links)append(link.first,link.second,rule.shadeMask,rule.previewMode==0?i:-1,range);
            for(const auto& fill:fillRows)if(fill.rule==i)append(fill.band,fill.row,rule.shadeMask,rule.previewMode==0?i:-1,range);
        }
    }
    if(result.size()>2048)throw std::runtime_error("Composed native color-link table is too large.");
    return result;
}
}
