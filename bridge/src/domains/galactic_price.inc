bool Priced(unsigned which)noexcept{
    return which==Propose||which==Focus||which==Freeze||which==EndSession||which==Borrow||which==Veto||Membership(which);
}
bool Measure(const Frame& f,const Request& p,const Scope& scope,const Order& order,
             tradition_quote::Table& table)noexcept{
    using Table=tradition_quote::Table;
    const auto b=f.b;
    // The proposal prices its live resolution type. Freeze and early
    // closure use separate entries in the community action database.
    __try{
        if(p.which==Propose||p.which==Focus||p.which==Freeze||p.which==EndSession){
            if(p.which==Focus&&Pointer(b+0xBA2A66)!=0x8B8B48FF9814F5E8ULL)return false;
            if(Pointer(b+0x523F60)!=0x5756551024548948ULL||
                Pointer(b+0xBA19CB)!=0x48000036708B8D48ULL||Pointer(b+0xBA1A06)!=0x8B8B48FF982555E8ULL||
                Pointer(b+0xBA7468)!=0x48027B01C1058B48ULL||Pointer(b+0xBA74AD)!=0x058B4CFF97CAAEE8ULL||
                Pointer(b+0xBA79DB)!=0x48027AFC4E058B48ULL||Pointer(b+0xBA7A20)!=0x8B8B48FF97C53BE8ULL)return false;
            static_assert(glob::TGameDatabase_CGalacticCommunityActionDatabase_pInstance==0x3357630);
            const bool selected=p.which==Propose||p.which==Focus;
            const auto slot=selected?Types:glob::TGameDatabase_CGalacticCommunityActionDatabase_pInstance;
            const auto database=Pointer(b+slot);
            if(!database)return false;
            const auto type=selected?scope.type:Pointer(database+(p.which==Freeze?0x90:0xA0));
            if(!type)return false;
            struct Cost {Id country,other;Ptr modifiers,type;};
            Cost cost{f.c,InvalidId,f.actor+0x3670,type};
            reinterpret_cast<void(*)(Cost*,Table*,std::int64_t,void*)>(b+0x523F60)(&cost,&table,100000,nullptr);
            return Is(b+slot,database);
        }
        if(p.which==Veto){
            if(Pointer(b+0xBA60DF)!=0x058B4CFFFFFD2CE8ULL||Pointer(b+0xBA5E10)!=0x6C894808245C8948ULL||
               Pointer(b+0xBA5EE3)!=0x1D8B4CFF97E078E8ULL||Pointer(b+0xBA6024)!=0x5C8B48FF90D837E8ULL)return false;
            reinterpret_cast<void(*)(Ptr,Table*)>(b+0xBA5E10)(order.at,&table);
            return true;
        }
        if(p.which==Borrow){
            if(Pointer(b+0x79B781)!=0x48022ABEB0158D48ULL||Pointer(b+0x79B788)!=0xE8022ABE890D8D48ULL||
               Pointer(b+0x79B78F)!=0x4F8D480038FA7CE8ULL||Pointer(b+0xB2B210)!=0x548948182444894CULL||
               Pointer(b+0x79B798)!=0xC86348FFFEE783E8ULL||Pointer(b+0x79B7A0)!=0x48000186A0C16948ULL||
               Pointer(b+0x79B7B3)!=0x8B8B48FFD180A8E8ULL||Pointer(b+0x4B3860)!=0x48575620245C8948ULL)return false;
            reinterpret_cast<void(*)(Ptr,Ptr,Table*)>(b+0xB2B210)(b+0x2A47618,b+0x2A47638,&table);
            std::int64_t factor=100000LL*p.total;
            reinterpret_cast<void(*)(Table*,std::int64_t*)>(b+0x4B3860)(&table,&factor);
            return true;
        }
        if(!Membership(p.which))return false;
        static_assert(glob::TGameDatabase_CStrategicResourceDatabase_pInstance==0x3357AD8);
        const auto database=Pointer(b+glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
        const auto resource=Pointer(database+0xA0),defs=Pointer(database+rt::TGameDatabase_items);
        Id index{};
        if(!database||!resource||!defs||!Read(resource+8,index)||index>=table.storage.size||
           !Is(defs+8*index,resource))return false;
        std::int64_t fee{};
        if(p.which==Join){
            if(Pointer(b+0xBA523C)!=0x48027B2895058B48ULL||Pointer(b+0xBA524A)!=0x48027F1ED71D8B48ULL||
               Pointer(b+0xBA5279)!=0x1B3D80FFD3CF92E8ULL||!Read(b+0x3397128,fee))return false;
        }else{
            if(Pointer(b+0xBA5807)!=0x8F8B48000004E4E8ULL||Pointer(b+0xBA5CF0)!=0x44EE158B48CA8B4CULL||
               Pointer(b+0xBA5D30)!=0xBA00003440806348ULL||Pointer(b+0xBA5845)!=0x058B44FFD3C9C6E8ULL||
               reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*)>(b+0xBA5CF0)(order.at,&fee)!=&fee)return false;
        }
        table.storage.data[index]=fee;
        return Is(database+0xA0,resource)&&Is(database+rt::TGameDatabase_items,defs);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J Price(const Frame& f,const Request& p,const Scope& scope,const Order& order){
    auto result=tradition_quote::MeasurePrice(f.b,f.actor,f.c,[&](Ptr,Ptr,tradition_quote::Table& table){
        return Measure(f,p,scope,order,table);
    },true);
    result["scope"]=Actions[p.which];
    if(!result.value("available",false))result["reason"]="community_price_unavailable";
    return result;
}
