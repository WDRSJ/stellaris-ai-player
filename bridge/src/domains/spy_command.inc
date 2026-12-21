struct Order {
    Ptr b{},at{};
    unsigned which{};
    explicit Order(Ptr image):b(image){}
    Order(const Order&)=delete;
    Order& operator=(const Order&)=delete;
    ~Order(){Release();}
    void Release() noexcept {
        const auto object=std::exchange(at,Ptr{});
        if(!object||which>=layouts.size()||Pointer(object)!=b+layouts[which].vt)return;
        __try{reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+layouts[which].release)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    template<class T>void Put(Ptr field,T value)noexcept{
        std::memcpy(reinterpret_cast<void*>(at+field),&value,sizeof(value));
    }
    // Fill a factory-owned payload only. 144FF40/144FF59 deep-copy
    // the chosen assets and target; the destructor owns that array.
    bool Init(Id actor,const Request& r,const Selection* selection=nullptr)noexcept {
        if(at||!Profile(b,r.which))return false;
        which=r.which;
        const auto& s=layouts[which];
        __try {
            at=reinterpret_cast<Ptr(*)()>(b+s.factory)();
            if(!at||Pointer(at)!=b+s.vt)return false;
            if(which==Start){
                if(!selection||!Is(at+create::country,InvalidId)||!Is(at+create::spy_network,InvalidId)||
                   !Is(at+create::espionage_assets,b+ArrayTable)||!Is(at+create::espionage_assets+8,Ptr{})||
                   !Is(at+create::espionage_assets+0x14,Id{})||!Is(at+create::target,b+TargetTable)||
                   Pointer(b+0x426F60)!=0x4802136E91058D48ULL||
                   Pointer(b+0x144FF40)!=0xE0458BFEDCD77BE8ULL||Pointer(b+0x144FF59)!=0x4DB60FFEFD7002E8ULL)return false;
                const auto target=selection->Find(r.target);
                if(!target||!ValidTarget(b,*target))return false;
                Put(create::country,actor);
                Put(create::spy_network,r.network);
                Put(create::espionage_operation,selection->type);
                Put(create::auto_accept,std::uint8_t(r.accept));
                if(!r.assets.empty())reinterpret_cast<void(*)(Ptr,Id,const Id*,Id)>(b+0x21D6C0)(
                    at+create::espionage_assets,0,r.assets.data(),static_cast<Id>(r.assets.size()));
                return reinterpret_cast<Ptr(*)(Ptr,const Target*)>(b+0x426F60)(at+create::target,target)==at+create::target;
            }
            if(!Is(at+0x20,InvalidId)||!Is(at+0x24,InvalidId))return false;
            if(which==Cancel){
                if(!Is(at+cancel::espionage_operation,InvalidId))return false;
                Put(cancel::country,actor);
                Put(cancel::spy_network,r.network);
                Put(cancel::espionage_operation,r.operation);
            }else{
                Put(automatic::country,actor);
                Put(automatic::espionage_operation,r.operation);
                Put(automatic::auto_accept,std::uint8_t(r.accept));
            }
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* explain=nullptr)const noexcept{
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(b+layouts[which].check)(at,explain)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run()const noexcept{
        __try{reinterpret_cast<void(*)(Ptr)>(b+layouts[which].execute)(at);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool Matches(Ptr command,const Frame& f,const Request& r,const Selection* selection) {
    if(!command||Pointer(command)!=f.b+layouts[r.which].vt)return false;
    if(r.which==Cancel)return Is(command+cancel::country,f.c)&&Is(command+cancel::spy_network,r.network)&&
        Is(command+cancel::espionage_operation,r.operation);
    if(r.which==Auto)return Is(command+automatic::country,f.c)&&Is(command+automatic::espionage_operation,r.operation)&&
        Is(command+automatic::auto_accept,std::uint8_t(r.accept));
    Target payload;
    Refs assets;
    const auto target=selection?selection->Find(r.target):nullptr;
    return target&&selection->Stable()&&Is(command+create::country,f.c)&&Is(command+create::spy_network,r.network)&&
        Is(command+create::espionage_operation,selection->type)&&Is(command+create::auto_accept,std::uint8_t(r.accept))&&
        Is(command+create::espionage_assets,f.b+ArrayTable)&&List(command+create::espionage_assets,MaxAssets,assets)&&
        assets==r.assets&&Read(command+create::target,payload)&&payload.kind==target->kind&&payload.id==target->id&&
        ValidTarget(f.b,payload)&&f.Available(assets);
}
struct PriceFacts {
    std::int64_t power{},remaining{},difficulty{},withoutAssets{};
    bool powerRead{},difficultyRead{},baselineRead{};
};
// Setup and active phases have different base values. 5C3DB0 takes
// the first stage of the live type, 89A610 takes the running stage.
bool Difficulty(const Frame& f,Ptr type,Ptr modifiers,Ptr operation,std::int64_t& raw,void* text=nullptr)noexcept{
    const auto b=f.b;
    if(Pointer(b+0x5C3E50)!=0x54894820245C8948ULL||Pointer(b+0x5C3E9A)!=0xB58B4800125941E8ULL||
       Pointer(b+0x6E97E0)!=0x8B4820EC83485340ULL)return false;
    if(operation){
        if(Pointer(b+0x144D537)!=0x4500000140828D4CULL||Pointer(b+0x144D547)!=0xC78B48FF44D0C4E8ULL||
           Pointer(b+0x89A610)!=0x6C894808245C8948ULL||Pointer(b+0x89A684)!=0x48000002D8808B4DULL||
           Pointer(b+0x89A6A0)!=0x6C8B48FFD297ABE8ULL)return false;
        __try{
            return reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*,Ptr,void*)>(b+0x89A610)(
                operation,&raw,modifiers,text)==&raw;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    if(Pointer(b+0x144DAFD)!=0xC58B49FF1762AEE8ULL||Pointer(b+0x5C3DB0)!=0x83485708245C8948ULL||
       Pointer(b+0x5C3E02)!=0x0000000094BB8341ULL||Pointer(b+0x5C3E3D)!=0xC38B480000000EE8ULL)return false;
    __try{
        return reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*,Ptr,Ptr,void*)>(b+0x5C3DB0)(
            type,&raw,f.network,modifiers,text)==&raw;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Measure(const Frame& f,const Selection& selected,Ptr assets,tradition_quote::Table& table,PriceFacts& facts,
    bool preview,void* text)noexcept{
    const auto b=f.b;
    if(Pointer(b+0x144F282)!=0x8D4890FF29B9F9E8ULL||Pointer(b+0x144F3A4)!=0x458B48FF179D67E8ULL||
       Pointer(b+0x144F4F6)!=0x458D4CFF173845E8ULL||Pointer(b+0x6EAC80)!=0x4C894810245C8948ULL||
       Pointer(b+0x5C9110)!=0x5756551024548948ULL||Pointer(b+0x5C2D40)!=0x74894810245C8948ULL||
       Pointer(b+0x6EA450)!=0x6C894810245C8948ULL||Pointer(b+0x4036B0)!=0x56084B8949DC8B4CULL)return false;
    // The browser and the validator both include modifiers from the exact
    // selected assets. Power is an ongoing network commitment, not a fee.
    alignas(16) std::uint8_t modifiers[0x180]{};
    struct Cost {Id network,country;void* modifiers;Ptr type;};
    Cost cost{f.ref,f.c,modifiers,selected.type};
    bool constructed=false,ok=false;
    __try {
        constructed=reinterpret_cast<void*(*)(void*,Ptr,Ptr)>(b+0x6EAC80)(modifiers,f.network+0xE8,assets)==modifiers;
        if(constructed){
            reinterpret_cast<void(*)(Cost*,tradition_quote::Table*,int,void*)>(b+0x5C9110)(&cost,&table,100000,nullptr);
            ok=true;
            facts.powerRead=reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*,void*,Ptr,void*)>(
                b+0x5C2D40)(selected.type,&facts.power,modifiers,f.other+0x3670,nullptr)==&facts.power&&
                reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*)>(b+0x6EA450)(f.network,&facts.remaining)==&facts.remaining;
            if(preview){
                facts.difficultyRead=Difficulty(f,selected.type,reinterpret_cast<Ptr>(modifiers),0,facts.difficulty,text);
                facts.baselineRead=Difficulty(f,selected.type,f.network+0xE8,0,facts.withoutAssets);
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    if(constructed){
        __try{reinterpret_cast<void(*)(void*)>(b+0x4036B0)(modifiers);}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    return ok;
}
J Price(const Frame& f,const Selection& selected,const Order& order,bool preview=false) {
    PriceFacts facts;
    choice_message::Buffer hover(f.b);
    auto quote=tradition_quote::MeasurePrice(f.b,f.owner,f.c,[&](Ptr,Ptr,tradition_quote::Table& table){
        return Measure(f,selected,order.at+create::espionage_assets,table,facts,preview,
            preview&&engine::semantic_detail::Profile(f.b)?&hover.data:nullptr);
    },true);
    quote["scope"]="spy_operation_upfront";
    if(!quote.value("available",false))quote["reason"]="spy_operation_quote_unavailable";
    if(facts.powerRead)quote.update({{"network_required_power_raw",std::to_string(facts.power)},
        {"network_remaining_power_raw",std::to_string(facts.remaining)},{"power_sufficient",facts.remaining>=facts.power}});
    if(facts.difficultyRead){
        quote["first_stage_difficulty_raw"]=std::to_string(facts.difficulty);
        const auto text=hover.text();
        if(!text.empty())quote["difficulty_explanation"]=text;
    }
    if(facts.baselineRead)quote["first_stage_difficulty_without_assets_raw"]=std::to_string(facts.withoutAssets);
    return quote;
}
bool Check(const Frame& f,const Request& r,const Selection* selected,Order& command,J& row,bool explain) {
    row.update({{"arguments",r.Args()},{"native_valid",nullptr},{"selectable",false}});
    if(!command.Init(f.c,r,selected)||!Matches(command.at,f,r,selected)||!f.Stable()) {
        row["reason"]="spy_command_unavailable";return false;
    }
    const int valid=command.Check();
    if(valid<0||!f.Stable()){row["reason"]="spy_validation_unavailable";return false;}
    row["native_valid"]=bool(valid);
    if(!valid) {
        row["reason"]="native_spy_order_rejected";
        if(explain&&engine::semantic_detail::Profile(f.b)){
            choice_message::Buffer why(f.b);
            if(command.Check(&why.data)==0){
                auto text=why.text();
                if(!text.empty())row["native_explanation"]=std::move(text);
            }
        }
    }
    if(selected&&explain)row["quote"]=Price(f,*selected,command,true);
    if(!f.Stable()||!Matches(command.at,f,r,selected)){
        row["native_valid"]=nullptr;row["reason"]="spy_order_scope_changed";return false;
    }
    row["selectable"]=bool(valid);
    return valid==1;
}
