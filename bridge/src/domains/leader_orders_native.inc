// 78E486 and 78E70E both return a newly constructed resource table.
// This one owns its buffer. It is not the borrowed price scratch table.
bool MeasureDismissal(Ptr b,Ptr person,tradition_quote::Table& t) noexcept {
    const auto db=Pointer(b+0x3357A00);
    if(!db||!person||Pointer(b+0x78E47F)!=0xE802BC957A0D8B48ULL||
       Pointer(b+0x63BE20)!=0x74894808245C8948ULL||Pointer(b+0x63BF4D)!=0x01CE8301186EAEE8ULL||
       Pointer(b+0x63BFEF)!=0x004D8D48D004014CULL||Pointer(b+0x17C2E00)!=0x83485710245C8948ULL||
       Pointer(b+0x17C2E1A)!=0x480131938F058D48ULL||Pointer(b+0x2ADC1B0)!=b+0x277C7E8||
       Pointer(b+0x277C7F8)!=b+0x1D04200||Pointer(b+0x1D04200)!=0xCA8B480874D28548ULL||
       Pointer(b+0x78E59C)!=0x50245C8B481050FFULL)return false;
    tradition_quote::Table native{};
    bool copied=false;
    __try {
        const auto table=reinterpret_cast<tradition_quote::Table*(*)(Ptr,tradition_quote::Table*,Ptr)>(
            b+0x63BE20)(db,&native,person);
        const auto count=t.storage.size;
        if(table==&native&&native.holder==&native.storage&&native.storage.data&&native.storage.size==count&&
           native.storage.capacity>=count&&reinterpret_cast<Ptr>(native.allocator)==b+0x2ADC1B0)
            copied=engine::Copy(t.storage.data,reinterpret_cast<Ptr>(native.storage.data),count*sizeof(std::int64_t));
        if(native.storage.data){
            if(reinterpret_cast<Ptr>(native.allocator)!=b+0x2ADC1B0)return false;
            native.storage.size=0;
            reinterpret_cast<void(*)(Ptr,std::int64_t*)>(b+0x1D04200)(b+0x2ADC1B0,native.storage.data);
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return copied;
}
J Price(const Frame& f) {
    auto q=tradition_quote::MeasurePrice(f.b,f.actor,f.c,[&](Ptr b,Ptr,tradition_quote::Table& t){
        return MeasureDismissal(b,f.person,t);
    },true);
    q["scope"]="dismiss_leader";
    if(!q.value("available",false))q["reason"]="dismissal_quote_unavailable";
    return q;
}
Ptr TraitLookup(Ptr b,Ptr str) noexcept {
    const auto db=Pointer(b+sdk::glob::TGameDatabase_CTraitDatabase_pInstance);
    if(!db||!str)return 0;
    __try {return reinterpret_cast<Ptr(*)(Ptr,Ptr)>(b+sdk::fn::CTraitDatabase_FindByName)(db,str);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
struct Order {
    Ptr b{},command{};
    unsigned which{};
    explicit Order(Ptr image):b(image){}
    Order(const Order&)=delete;
    Order& operator=(const Order&)=delete;
    ~Order(){Release();}
    void Release() noexcept {
        const auto at=command;command=0;
        if(!at||which>=layouts.size()||Pointer(at)!=b+layouts[which].vt)return;
        __try {reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+layouts[which].release)(at,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Init(Id actor,const Request& r) noexcept {
        if(command||!Profile(b,r.which))return false;
        which=r.which;
        const auto& s=layouts[which];
        const auto co=which==Pick?pick::country:fire::country;
        const auto lo=which==Pick?pick::leader:fire::leader;
        __try {
            command=reinterpret_cast<Ptr(*)()>(b+s.create)();
            if(!command||Pointer(command)!=b+s.vt||!Is(command+co,InvalidId))return false;
            std::memcpy(reinterpret_cast<void*>(command+co),&actor,sizeof(actor));
            if(which!=Auto){
                if(!Is(command+lo,InvalidId))return false;
                std::memcpy(reinterpret_cast<void*>(command+lo),&r.who,sizeof(r.who));
            }
            if(which!=Pick)return true;
            const auto str=command+pick::trait-0x10;
            return Is(str+0x28,Ptr{15})&&Is(str+0x20,Ptr{})&&
                reinterpret_cast<Ptr(*)(Ptr,const char*,std::size_t)>(b+sdk::fn::CString_Assign)(
                    str,r.key.data(),r.key.size())==str;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* why=nullptr) const noexcept {
        __try {return reinterpret_cast<bool(*)(Ptr,void*)>(b+layouts[which].validate)(command,why)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run() const noexcept {
        __try {reinterpret_cast<void(*)(Ptr)>(b+layouts[which].execute)(command);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Probe(const Frame& f,const Request& r,J& answer,bool explain) {
        answer["native_valid"]=nullptr;
        if(!f.Stable(true)||!Init(f.c,r)||!Is(command+(which==Pick?pick::country:fire::country),f.c)||
           (which!=Auto&&!Is(command+(which==Pick?pick::leader:fire::leader),r.who))||
           (which==Pick&&(engine::String(command+pick::trait)!=r.key||
            TraitLookup(b,command+pick::trait-0x10)!=f.trait))){
            answer["reason"]="leader_payload_unavailable";
            return false;
        }
        const int ok=Check();
        if(ok<0||!f.Stable(true)){answer["reason"]="leader_validation_unavailable";return false;}
        answer["native_valid"]=bool(ok);
        if(ok)return true;
        answer["reason"]="native_leader_order_rejected";
        if(explain&&engine::semantic_detail::Profile(b)){
            choice_message::Buffer why(b);
            if(Check(&why.data)==0){
                auto text=why.text();
                if(!text.empty())answer["native_explanation"]=std::move(text);
            }
        }
        return false;
    }
};
