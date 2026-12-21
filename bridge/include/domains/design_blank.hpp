#pragma once
#include "domains/design_catalog.hpp"
#include "sdk/access.hpp"
#include <array>
#include <cstddef>

namespace ai_player::design_blank {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Pointer;
using engine::Read;
namespace rt=sdk::rt;

// The designer's section picker compares both the numeric position ID and
// the mount name, including on hulls added by mods. Use the same check when
// offering sections and when applying the chosen template to the copy.
inline bool FitsMount(Ptr section,Ptr definition) {
    Id mount{},count{};
    Ptr data{};
    if(!section||!definition||!Read(section+0x38,mount)||
       !Read(definition+0x250,data)||!data||!Read(definition+0x25c,count)||count>1024)return false;
    const auto label=engine::String(section+sdk::ent::CShipDesignSection::slot);
    if(label.empty())return false;
    for(Id i=0;i<count;++i){
        const auto position=data+i*0x38;
        Id id{};
        if(Read(position+0x30,id)&&id==mount&&engine::String(position+0x10)==label)return true;
    }
    return false;
}

inline design_catalog::HullAccess Lookup(Ptr base,Id country,std::string_view key) {
#ifdef M56_PRODUCTION
    return design_catalog::Hull(base,country,key);
#else
    return {};
#endif
}

// The selector constructs a stack CShipDesign at 11E24D2, initializes the
// stage chain at 11E2502 and destroys the temporary at 11E251E. The country
// builder at 81BB24..81BBBF performs the same steps followed by the native
// section, required component, fitting and per-stage resource passes. Use
// those passes only. No collection creation, registration or naming here.
inline bool Profile(Ptr b) noexcept {
    return b&&sdk::kExeTimestamp==0x6B12A621&&
        Pointer(b+0x11e24d2)==0xe860244c8d48d233ULL&&Pointer(b+0x11e2502)==0x548d48ffd5a069e8ULL&&
        Pointer(b+0x11e2519)==0x600de860244c8d48ULL&&Pointer(b+0x81bb24)==0xc592e8cf8b48d233ULL&&
        Pointer(b+0x81bb36)==0x2fe8cf8b48d68b49ULL&&Pointer(b+0x81bb74)==0x8b48d78b48c78b45ULL&&
        Pointer(b+0x81bb82)==0x43e8cd8b48d78b48ULL&&Pointer(b+0x81bb8d)==0xd8e8cd8b48d78b48ULL&&
        Pointer(b+0xf380c0)==0x83485308244c8948ULL&&Pointer(b+0xf3c570)==0x74894808245c8948ULL&&
        Pointer(b+0xf38530)==0x6c894808245c8948ULL&&Pointer(b+0x81bc90)==0x54894818245c8948ULL&&
        Pointer(b+0x7e32d0)==0x4818408844c48b48ULL&&Pointer(b+0x7e1b70)==0x5756551824448944ULL&&
        Pointer(b+sdk::fn::CShipGrowthStage_UpdateResources)==0x54415718245c8948ULL;
}

class Draft {
    alignas(16) std::array<std::byte,0x208> bytes{};
    Ptr image{};
    static bool Construct(Ptr b,Ptr obj) noexcept {
        __try {return reinterpret_cast<Ptr(*)(Ptr,bool)>(b+0xf380c0)(obj,false)==obj;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static void Destroy(Ptr b,Ptr obj) noexcept {
        __try {reinterpret_cast<void(*)(Ptr)>(b+0xf38530)(obj);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    static const char* Populate(Ptr b,Ptr obj,Ptr hull,Ptr actor,Id seed) noexcept {
        using Pair=void(*)(Ptr,Ptr);
        const char* step="hull_stage_initialization_failed";
        __try {
            reinterpret_cast<Pair>(b+0xf3c570)(obj,hull);
            const auto stages=Pointer(obj+rt::CShipDesign_stages);
            Id count{},id{};
            if(!stages||!Read(obj+rt::CShipDesign_stages+12,count)||!count||count>32||
               Pointer(stages+rt::CShipGrowthStage_ship_size)!=hull||
               !Read(obj+rt::CShipDesign_id,id)||id!=engine::InvalidId)return step;
            // 11D8E4F uses a seed for section selection. Use the same country
            // seed on preview and submit without drawing from game RNG.
            step="native_hull_section_selection_failed";
            reinterpret_cast<void(*)(Ptr,Ptr,Id)>(b+0x81bc90)(actor,obj,seed);
            step="native_hull_core_selection_failed";
            reinterpret_cast<Pair>(b+0x7e32d0)(actor,obj);
            step="native_hull_fitting_failed";
            reinterpret_cast<Pair>(b+0x7e1b70)(actor,obj);
            step="native_hull_resources_failed";
            Id finalCount{};
            if(Pointer(obj+rt::CShipDesign_stages)!=stages||
               !Read(obj+rt::CShipDesign_stages+12,finalCount)||finalCount!=count)return step;
            for(Id i=0;i<count;++i)
                reinterpret_cast<void(*)(Ptr)>(b+sdk::fn::CShipGrowthStage_UpdateResources)(stages+i*0x110);
            return nullptr;
        } __except(EXCEPTION_EXECUTE_HANDLER){return step;}
    }
public:
    Draft()=default;
    Draft(const Draft&)=delete;
    Draft& operator=(const Draft&)=delete;
    ~Draft(){if(image)Destroy(image,address());}
    Ptr address() noexcept {return reinterpret_cast<Ptr>(bytes.data());}
    const char* Prepare(Ptr b,Ptr actor,Id country,Ptr hull) noexcept {
        if(image||!actor||!hull||!Profile(b))return "native_hull_profile_unavailable";
        if(!Construct(b,address()))return "native_hull_construction_failed";
        image=b;
        return Populate(b,address(),hull,actor,country);
    }
};
}
