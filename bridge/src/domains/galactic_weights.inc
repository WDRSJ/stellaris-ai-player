// The senate uses fixed point at two different scales. Member power is
// a 100000-based amount. Totals in 522280/5224F0 and the favors preview
// in 51C180 use 32768 per unit. Preserve both native values losslessly.
bool WeightProfile(Ptr b)noexcept{
    return Pointer(b+0x522280)==0x5741564155415540ULL&&Pointer(b+0x5224F0)==0x5741564155415540ULL&&
        Pointer(b+0x522293)==0x48E98B4C4C416348ULL&&Pointer(b+0x522503)==0x48E98B4C64416348ULL&&
        Pointer(b+0x52230E)==0x49000034389E8B48ULL&&Pointer(b+0x52257E)==0x49000034389E8B48ULL&&
        Pointer(b+0x52233A)==0x09BB490030B6D1E8ULL&&Pointer(b+0x5225AA)==0x09BB490030B461E8ULL&&
        Pointer(b+0x82DA10)==0x548948182444894CULL&&Pointer(b+0x6D1F9C)==0x558D48FFE502DFE8ULL&&
        Pointer(b+0x6D1FA8)==0x9C8B41FFE50543E8ULL&&Pointer(b+0x522760)==0x8D4820EC83485340ULL&&
        Pointer(b+0x52276E)==0x548D48FFFFFB0DE8ULL&&Pointer(b+0x52277B)==0x448B48FFFFFD70E8ULL&&
        Pointer(b+0x52279B)==0x4800320000D06948ULL;
}
struct Weight {
    std::int64_t yes{},no{},extra{};
    int percentage{},after{};
    bool ReadBallots(const Frame& f,const Motion& m,Ptr draft=0)noexcept{
        const auto b=f.b;
        if(!WeightProfile(b)||!m.object||Resolution(b,m.id)!=m.object)return false;
        using Total=std::int64_t*(*)(Ptr,std::int64_t*);
        __try{
            if(reinterpret_cast<Total>(b+0x522280)(m.object,&yes)!=&yes||
               reinterpret_cast<Total>(b+0x5224F0)(m.object,&no)!=&no||yes<0||no<0)return false;
            percentage=reinterpret_cast<int(*)(Ptr)>(b+0x522760)(m.object);
            if(percentage<0||percentage>100)return false;
            if(!draft)return true;
            if(Pointer(b+0x12F7DE0)!=0x48D08BFF22A9FBE8ULL||Pointer(b+0x12F7E04)!=0xF88B48FF224377E8ULL||
               Pointer(b+0x51C180)!=0x57565518245C8948ULL||Pointer(b+0x51C18C)!=0x48EA8B4808488B4DULL||
               Pointer(b+0x51C23C)!=0x088B480031160FE8ULL||Pointer(b+0x51C284)!=0x00841F0F66160148ULL||
               Pointer(b+0x82D850)!=0x6C894808245C8948ULL||Pointer(b+0x5227E0)!=0x74894810245C8948ULL||
               Pointer(b+0x52281A)!=0x476348FFFF9961E8ULL||Pointer(b+0x5228B1)!=0x4800320000D06948ULL)return false;
            if(reinterpret_cast<std::int64_t*(*)(std::int64_t*,Ptr,Ptr)>(b+0x51C180)(&extra,f.actor,draft)!=&extra||
               extra<0)return false;
            after=reinterpret_cast<int(*)(Ptr,Ptr,Ptr)>(b+0x5227E0)(m.object,f.actor,draft);
            return after>=0&&after<=100;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    J Row(bool preview=false)const{
        J row={{"support_raw",std::to_string(yes)},{"opposition_raw",std::to_string(no)},
            {"raw_per_unit",32768},{"support_percent",percentage}};
        if(preview){
            row["favors_weight_raw"]=std::to_string(extra);
            row["preview_support_percent"]=after;
        }
        return row;
    }
};
void AddPower(Ptr b,Id c,J& row){
    const auto actor=Country(b,c);
    std::int64_t value{};
    if(WeightProfile(b)&&actor&&Read(actor+0x3438,value)&&value>=0&&Country(b,c)==actor){
        row["diplomatic_weight_raw"]=std::to_string(value);
        row["weight_raw_per_unit"]=100000;
    }
}
