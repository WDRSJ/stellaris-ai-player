// Read-only visibility of *rejected* buildables. A database entry alone
// is not a player candidate. Keep the native command verdict independent
// from these predicates so missing prerequisites never imply permission.
// 4.6.2: 4A8990/4A8A26 use country requirements + building.potential with
// CColony. 4CA437/4CA472 use the district requirements + CColonyCarrier.
int DefinitionPotential(std::uintptr_t b,const Planet& p,std::uintptr_t def,bool building) noexcept {
    static_assert(sdk::kExeTimestamp==0x6B12A621);
    const auto potential=b+(building?0x4A7820:0x4C9BE0);
    const auto context=building?p.colony:p.carrier;
    if(!context||!p.country||!def||Pointer(potential)!=0x74894810245c8948ULL||
        Pointer(potential+0x20)!=(building?0x45f18b48f88b4d00ULL:0x48f28b4cf88b4d00ULL)||
        Pointer(b+0x817C80)!=0x8b4820ec83485340ULL||
        Pointer(b+0x4A899B)!=0x4c000005a0968d48ULL||Pointer(b+0x4CA446)!=0x45000008f8938d48ULL)return -1;
    using Gate=bool(*)(std::uintptr_t,std::uintptr_t,void*);
    __try {
        const auto tech=reinterpret_cast<std::uintptr_t(*)(std::uintptr_t)>(b+0x817C80)(p.country);
        if(!tech||tech!=Pointer(p.country+0x2f58))return -1;
        const auto satisfies=Pointer(Pointer(tech)+0x98);
        if(satisfies<b||satisfies>=b+0x2400000)return -1;
        if(!reinterpret_cast<Gate>(satisfies)(tech,def+(building?0x5A0:0x8F8),nullptr))return 0;
        return reinterpret_cast<Gate>(potential)(def,context,nullptr)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// Zone eligibility uses the slot's *type*, not the district or the active
// CZone. 4BAF52 -> 4BB410 checks membership (+90/+9c) and both potentials.
// Reproduce the temporary colony CEventScope shared with 4A79B2..4A7A49.
int SlotPotential(std::uintptr_t b,std::uint32_t colony,std::uintptr_t def,std::uintptr_t slotType) noexcept {
    if(!def||!slotType||colony==InvalidId||Pointer(b+0x4BB410)!=0x6c894808245c8948ULL||
        Pointer(b+0x4BB436)!=0x4900000090908b4dULL||Pointer(b+0x255DDB8)!=b+0x429800||
        Pointer(b+0x429770)!=0x8b4820ec83485340ULL||Pointer(b+0x2D00B0)!=0x8b4820ec83485340ULL)return -1;
    alignas(16) std::uint64_t scope[0x170/8]{};
    using Init=void*(*)(void*);
    using Free=void(*)(void*);
    using Gate=bool(*)(std::uintptr_t,void*,std::uintptr_t,void*);
    int result=-1;
    __try {
        reinterpret_cast<Init>(b+0x429770)(scope);
        __try {
            if(scope[0]==b+0x255DDB8){
                scope[1]=0x10000000000ULL;
                scope[2]=colony;
                result=reinterpret_cast<Gate>(b+0x4BB410)(def,scope,slotType,nullptr)?1:0;
            }
        } __finally {reinterpret_cast<Free>(b+0x2D00B0)(scope);}
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    return result;
}

bool IdentifiedQueue(const std::optional<std::vector<QueueItem>>& items){
    return items&&!std::ranges::any_of(*items,[](const QueueItem& item){return item.type=="unknown";});
}
