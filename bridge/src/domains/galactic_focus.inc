namespace {
constexpr std::string_view FocusCategory="resolution_category_galactic_focus";
bool FocusProfile(Ptr b)noexcept{
    // change_focus_button (+D8 emperor, +E0 custodian) opens 1094A00.
    // The accept button is bound at 1090DA8 to the +14F8 callback.
    // BA2B10 checks affordability. It does not enforce the UI's role
    // or category. Never expose this command as general passage.
    return PassedProfile(b)&&TypeProfile(b)&&Pointer(b+0x1090C13)==0x48015562C6158D48ULL&&
        Pointer(b+0x1090C57)==0xFF00001358968D49ULL&&Pointer(b+0x1090CB6)==0xFF00001358968D49ULL&&
        Pointer(b+0x108E417)==0x480000EED2058D48ULL&&Pointer(b+0x109D346)==0xCCCCCCFFFF76B5E9ULL&&
        Pointer(b+0x1095580)==0x75040000035083F6ULL&&Pointer(b+0x1095589)==0x02EB000001788B8BULL&&
        Pointer(b+0x1095593)==0x8B48C2950F20483BULL&&Pointer(b+0x1095599)==0xE8000000E08F8B48ULL&&
        Pointer(b+0x10955A5)==0x74040000035083F6ULL&&Pointer(b+0x10955AE)==0x3B4100000178B38BULL&&
        Pointer(b+0x10955B4)==0x48C2950F20763B41ULL&&Pointer(b+0x10955BB)==0xE8000000D88F8B48ULL&&
        Pointer(b+0x1094BD8)==0x0F0155247105100FULL&&Pointer(b+0x1094BE2)==0x0F015524770D100FULL&&
        Pointer(b+0x1094BED)==0x660155247C05B70FULL&&Pointer(b+0x1094C45)==0x8B48077400717F80ULL&&
        Pointer(b+0x1090D64)==0x480145770D158D48ULL&&Pointer(b+0x1090DA8)==0xFF000014F8968D49ULL&&
        Pointer(b+0x108E615)==0x480000ED34058D48ULL&&Pointer(b+0x109D3B3)==0x480151857E2D8D48ULL&&
        Pointer(b+0x109D3DD)==0x48D23348247C8948ULL&&Pointer(b+0x109D3E9)==0x74C084FFB05722E8ULL&&
        Pointer(b+0x109D46A)==0x058B48FF5F32C1E8ULL&&Pointer(b+0xBA2AF3)==0x8B4890FFB2F8D8E8ULL&&
        Pointer(b+0x6D24A4)==0x74C084000076A7E8ULL&&Pointer(b+0x6D9B8E)==0xEE83000001F4B58BULL&&
        Pointer(b+0x6D9BFE)==0xC0842A75187F394CULL&&Pointer(b+0x6D2510)==0x8B482A751867394CULL&&
        Pointer(b+0x6D254F)==0xF6854DFFFFAB6CE8ULL&&Pointer(b+0x6D25D9)==0x058B4CFFFFAAE2E8ULL&&
        Pointer(b+0x6CD0C0)==0x6C894808245C8948ULL&&Pointer(b+0x6D266C)==0x058B4CFFC3685FE8ULL&&
        Pointer(b+0x6D26C3)==0x7C8B4800000018E8ULL;
}
bool FocusRole(const Frame& f){
    return f.Member()&&Is(f.community+hub::leader,f.c);
}
bool FocusOption(const Frame& f,const Definition& row){
    // 1094BD8 looks up the one category by its 34-byte key. These
    // entries are selected directly, without a country/ideology target.
    return row.categoryKey==FocusCategory&&!row.Targeted()&&row.Stable()&&
        Is(row.category+0x71,std::uint8_t{})&&VisibleType(f,row.type)==1;
}
struct FocusState {
    bool already{};
    Id existing{InvalidId};
    bool Open(const Frame& f,const Request& p,Ptr& type,Motion& prior){
        if(!FocusRole(f)||!FocusProfile(f.b))return false;
        Catalog catalog;
        if(!catalog.Open(f))return false;
        const auto option=catalog.Get(p.key);
        if(!option||!FocusOption(f,*option))return false;
        type=option->type;
        // 6D23D0 first checks passed entries, then reuses a matching
        // current, proposed, or previously failed resolution in that
        // order. Preserve an earlier sponsor when a motion is reused.
        for(const auto id:f.passed){
            const auto at=Resolution(f.b,id);
            if(!at)return false;
            if(Is(at+law::type,type)){already=true;break;}
        }
        if(!already){
            if(f.Current(f.voting)&&Is(Resolution(f.b,f.voting)+law::type,type))existing=f.voting;
            for(const auto list:{hub::proposed,hub::failed}){
                if(existing!=InvalidId)break;
                List ordered;
                if(!dt::Array(f.community+list,MaxRows,ordered))return false;
                for(auto id:ordered){
                    const auto at=Resolution(f.b,id);
                    if(!at)return false;
                    if(Is(at+law::type,type)){existing=id;break;}
                }
            }
            if(existing!=InvalidId&&(!prior.Open(f.b,existing)||prior.type!=type||prior.target.id!=InvalidId))return false;
        }
        return FocusRole(f)&&option->Stable()&&catalog.types.Stable()&&catalog.categories.Stable();
    }
};
}
