#pragma once
#include "core/authority.hpp"
#include <string_view>

namespace ai_player::country_flag {
// 4.6.2 AB5D78..AB5D92 passes a borrowed string view. 1C407C0 only
// looks up an existing flag id, returning FFFF when unregistered, and
// 3B0280 tests membership against this country's flag array.
inline int Present(std::uintptr_t image,std::uint32_t country,std::uintptr_t actor,
                   std::string_view name) noexcept{
    using Ptr=std::uintptr_t;
    using Id=std::uint32_t;
    if(!authority::Actor(image,country,actor)||name.empty()||name.size()>256||
       engine::Pointer(image+0x1C407C0)!=0x38EC834856415340ULL||
       engine::Pointer(image+0x3B0280)!=0x85C933451C416348ULL)return -1;
    struct Text {const char* data;Id length;Id unused;};
    Text text{name.data(),static_cast<Id>(name.size()),0};
    std::uint16_t id=UINT16_MAX;
    Id count{},capacity{};
    const auto at=actor+0x1EC8;
    if(!engine::Read(at+0x1C,count)||!engine::Read(at+0x18,capacity)||count>capacity||
       count>65536||(count&&!engine::Pointer(at+0x10)))return -1;
    __try{
        using Lookup=std::uint16_t*(*)(std::uint16_t*,const Text*);
        if(reinterpret_cast<Lookup>(image+0x1C407C0)(&id,&text)!=&id)return -1;
        if(id==UINT16_MAX)return 0;
        return reinterpret_cast<bool(*)(Ptr,std::uint16_t)>(image+0x3B0280)(at,id)?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
}
