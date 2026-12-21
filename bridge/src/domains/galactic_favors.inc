namespace {
bool BorrowProfile(Ptr b)noexcept{
    return Pointer(b+0x79A890)==0x74894810246C8948ULL&&Pointer(b+0x79A8A5)==0x46894800005AD6E8ULL&&
        Pointer(b+0x79A90F)==0x7F8B48000085ACE8ULL&&Pointer(b+0x79A925)==0x43B60F4674003F80ULL&&
        Pointer(b+0x79A969)==0x48CDFF00008902E8ULL&&Pointer(b+0x79A96E)==0x83480CC78348CDFFULL&&
        Pointer(b+0x7A0380)==0x048B486528EC8348ULL&&Pointer(b+0x12F8CAB)==0x8B4890FF4A1BE0E8ULL&&
        Pointer(b+0x12F8D8B)==0xD23390FF4A1B00E8ULL&&Pointer(b+0x789F20)==0x48C0334508498B4CULL&&
        Pointer(b+0x789F60)==0x0CC2834808420344ULL&&Pointer(b+0x79B310)==0x4E8B410042CE9BE8ULL&&
        Pointer(b+0x79B319)==0x8C0F000001088839ULL&&Pointer(b+0x79B391)==0x85000035B4978B41ULL&&
        Pointer(b+0x79B3D1)==0x8E0F02BBF639053BULL&&Pointer(b+0x79B58B)==0xD08B44FFFEE990E8ULL&&
        Pointer(b+0x82EA55)==0x1F0F000001088689ULL&&Pointer(b+0x82E6F2)==0x48000035A8818B48ULL&&
        Pointer(b+0x12F73C8)==0x4800003058B88B4CULL&&Pointer(b+0x12F7403)==0x0F0000000108B883ULL&&
        Pointer(b+0x12F7410)==0xCE8B48D68B0C588BULL&&Pointer(b+0x12F742B)==0x0000018824848B49ULL;
}
struct Slot {Id occupied,country,count;};
struct Source {Ptr unused;const Slot* rows;Id count,mask;std::uint8_t extra,padding[3];float load;};
static_assert(sizeof(Slot)==12&&sizeof(Source)==0x20);
// 12F8CAB/12F8D8B use the game's copy constructor. It consumes count
// occupied rows and reinserts each country/count pair into a new native
// container. Only the native allocation travels with the command.
bool CopyFavors(Ptr b,Ptr at,const Source& source)noexcept{
    __try{
        if(!Is(at+8,reinterpret_cast<Ptr(*)()>(b+0x7A0380)())||!Is(at+0x10,Ptr{})||
            !Is(at+0x18,std::uint8_t{})||!Is(at+0x1C,0.9f))return false;
        return reinterpret_cast<Ptr(*)(Ptr,const Source*)>(b+0x79A890)(at,&source)==at;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool FillFavors(Ptr b,Ptr at,const Credits& amounts){
    if(amounts.empty()||amounts.size()>MaxCredits)return false;
    Slot slots[MaxCredits+1]{};
    Id n{};
    for(const auto& [id,amount]:amounts)slots[n++]={1,id,amount};
    slots[n].occupied=0xFF;
    return CopyFavors(b,at,Source{0,slots,n,n-1,0,{},0.9f});
}
// Match 789F20, including its end sentinel. Never follow an unbounded
// probe chain when decoding another participant's native command.
bool ReadFavors(Ptr at,Credits& out,Id& total,Id maximum=MaxRows){
    Ptr data{};
    Id count{},mask{};
    std::uint8_t extra{},end{};
    if(!Read(at+8,data)||!data||!Read(at+0x10,count)||count>maximum||
       !Read(at+0x14,mask)||mask>MaxRows*4||!Read(at+0x18,extra))return false;
    const Id limit=mask+1+extra;
    if(count>limit||!Read(data+limit*sizeof(Slot),end)||end!=0xFF)return false;
    for(Id i=0;i<limit;++i){
        const auto entry=data+i*sizeof(Slot);
        std::uint8_t occupied{};
        if(!Read(entry,occupied))return false;
        if(!occupied)continue;
        Id c{},n{};
        if(out.size()>=count||!Read(entry+4,c)||c==InvalidId||!Read(entry+8,n)||!n||n>INT32_MAX-total||
           !out.emplace(c,n).second)return false;
        total+=n;
    }
    return out.size()==count&&Is(at+8,data)&&Is(at+0x10,count)&&Is(at+0x14,mask)&&Is(at+0x18,extra);
}
struct Ledger {
    Credits available,used;
    Id spent{},cap{};
    bool operator==(const Ledger&)const=default;
    Id Remaining()const{return spent>=cap?0:cap-spent;}
    bool Open(const Frame& f,Id id){
        if(!BorrowProfile(f.b)||!Read(f.b+0x335AA10,cap)||cap>INT32_MAX)return false;
        // The UI walks only this empire's outgoing relationships and
        // intersects them with the community membership list.
        std::vector<Ptr> relations;
        if(!dt::Array(f.actor+0x3050,MaxRows,relations))return false;
        for(const auto rel:relations){
            Id other{};
            std::int32_t held{};
            if(!rel)continue;
            if(!Read(rel+0x108,held))return false;
            if(held<=0)continue;
            if(!Is(rel+sdk::ent::CRelation::owner,f.c)||!Read(rel+sdk::ent::CRelation::country,other))return false;
            if(other==f.c||!f.members.contains(other))continue;
            if(!Country(f.b,other)||!available.emplace(other,static_cast<Id>(held)).second)return false;
        }
        Ptr rows{};
        Id size{};
        if(!Read(f.actor+0x35A8,rows)||!Read(f.actor+0x35B4,size)||size>MaxRows||(size&&!rows))return false;
        bool found=false;
        for(Id i=0;i<size;++i){
            const auto row=rows+0x30*i;
            Id ref{};
            if(!Read(row+8,ref))return false;
            if(ref!=id)continue;
            if(found||!ReadFavors(row+0x10,used,spent)||!Is(row+8,id))return false;
            found=true;
        }
        return Is(f.actor+0x35A8,rows)&&Is(f.actor+0x35B4,size)&&Is(f.b+0x335AA10,cap);
    }
    bool Apply(const Request& p){
        if(p.total>Remaining()||!p.total)return false;
        for(const auto& [id,n]:p.favors){
            auto row=available.find(id);
            if(row==available.end()||row->second<n)return false;
            row->second-=n;
            if(!row->second)available.erase(row);
            used[id]+=n;
        }
        spent+=p.total;
        return true;
    }
};
}
