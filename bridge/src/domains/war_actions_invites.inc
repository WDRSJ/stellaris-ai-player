// Ordinary war invitations (4.6.2). The UI sends country references,
// not the {country, goal} entries used by action_start_proxy_war.
namespace invite {
constexpr Address RefArray=0x24E8370,Insert=0x21D6C0,SidesArray=0x2529940;
constexpr Address Eligible=0x80BA10,Willing=0x80B110,Project=0x9E51A0,Free=0x210B60;
bool Profile(Address b) noexcept {
    return b&&Pointer(b+declareTable+0x10)==b+0xAD2C50&&Pointer(b+declareTable+0x148)==b+0xAD2DB0&&
        Pointer(b+0xAD2C8E)==0x004131BA70468D4CULL&&Pointer(b+0xAD2E79)==0x244C8948704E8D4CULL&&
        Pointer(b+0xACE3DA)==0xC701A19F8F058D48ULL&&Pointer(b+Insert)==0x6C894818245C8948ULL&&
        Calls(b,0x125035D,Insert)&&Calls(b,0x124FEB9,Eligible)&&Calls(b,0xAD4879,Eligible)&&
        Calls(b,0x124AC94,Willing)&&Calls(b,0x124A9BF,Willing)&&Calls(b,0x124DA7D,Project)&&
        Calls(b,0xAD51BE,Project)&&Calls(b,0xAD5200,Free)&&
        Pointer(b+Eligible)==0x6C894810245C8948ULL&&Pointer(b+Willing)==0x6C894808245C8948ULL&&
        Pointer(b+Project)==0x54894818245C8948ULL&&Pointer(b+Free)==0x6C894808245C8948ULL&&
        Pointer(b+0xAD5164)==0x4801A547D5058D48ULL&&Pointer(b+0x9E5874)==0x4D8D491775E48545ULL;
}
struct Array {Address table{},data{};Id capacity{},count{};};
static_assert(sizeof(Array)==0x18);
bool Matches(Address b,Address action,std::span<const Id> ids) noexcept {
    Array list;
    if(!Read(action+0x70,list)||list.table!=b+RefArray||list.count!=ids.size()||list.capacity<list.count||
       !list.data)return false;
    for(Id i=0;i<list.count;++i){
        Id actual{};
        if(!Read(list.data+4*i,actual)||actual!=ids[i])return false;
    }
    return true;
}
bool Fill(Address b,Address action,std::span<const Id> ids) noexcept {
    Array initial;
    if(ids.empty()||ids.size()>MaxInvited||!Profile(b)||!Read(action+0x70,initial)||
       initial.table!=b+RefArray||initial.count||initial.capacity||initial.data)return false;
    __try {
        // 125035D inserts the same refs with the same CPdxArray ABI.
        // The private action's own destructor (ACE3E1) releases storage.
        reinterpret_cast<void(*)(Address,Id,const Id*,Id)>(b+Insert)(action+0x70,0,ids.data(),Id(ids.size()));
        return Matches(b,action,ids);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// AD5164..AD5200, 124D9EF..124DA7D. Derive automatic participants
// before permitting manual invitations, including treaty and subject
// obligations. Keep the projected roster local to this request.
struct Roster {
    std::set<Id> attackers,defenders;
    static bool Calculate(const Frame& f,Address goal,const Array& extra,Array* sides) noexcept {
        __try {
            reinterpret_cast<void(*)(Array*,Address,Address,const Array*,Address)>(f.base+Project)(
                sides,f.from,f.to,&extra,goal);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static void Release(Address b,Array* sides) noexcept {
        __try {reinterpret_cast<void(*)(Array*)>(b+Free)(sides);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Open(const Frame& f,Address goal,std::span<const Id> ids={}) {
        if(!goal||!Profile(f.base)||!f.Safe())return false;
        Array sides[2]{{f.base+SidesArray},{f.base+SidesArray}};
        // The extra array is input only (9E521F..9E5292).
        const Array extra{f.base+RefArray,reinterpret_cast<Address>(ids.data()),Id(ids.size()),Id(ids.size())};
        struct Owner {Address b;Array* rows;~Owner(){Release(b,rows);}} owner{f.base,sides};
        if(!Calculate(f,goal,extra,sides))return false;
        for(unsigned i=0;i<2;++i){
            const auto& row=sides[i];
            if(!row.count||row.count>row.capacity||row.count>65536||!row.data)return false;
            for(Id j=0;j<row.count;++j){
                Id id{};
                if(!Read(row.data+j*0x18+ent::SWarParticipant::country,id)||id==InvalidId||
                   !(i?defenders:attackers).insert(id).second)return false;
            }
        }
        return attackers.contains(f.country)&&defenders.contains(f.target)&&f.Safe();
    }
};
// IsPotential and the checkbox tooltip are distinct. The latter tests
// willingness and can supply an explanation (124AC88..124AC94). A
// positive result never certifies that a human accepted or joined.
int Verdict(const Frame& f,Address other,Address reason=0) noexcept {
    __try {
        if(!reinterpret_cast<bool(*)(Address,Address,Address)>(f.base+Eligible)(other,f.from,f.to))return 0;
        return reinterpret_cast<bool(*)(Address,Address,Address,Address)>(f.base+Willing)(
            other,f.from,f.to,reason)?2:1;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void Explain(const Frame& f,Address other,Json& row) {
    row["reason"]="invitation_not_willing";
    if(!engine::semantic_detail::Profile(f.base))return;
    choice_message::Buffer why(f.base);
    if(Verdict(f,other,reinterpret_cast<Address>(&why.data))!=1)return;
    auto text=why.text();
    if(!text.empty())row["native_explanation"]=std::move(text);
}
struct Requested {
    std::vector<Id> ids;
    bool Parse(Id c,Id target,const Json& p) {
        if(!p.contains("invited_attacker_ids"))return true;
        const auto& list=p.at("invited_attacker_ids");
        if(!list.is_array()||list.empty()||list.size()>MaxInvited)return false;
        std::set<Id> seen{c,target};
        for(const auto& item:list){
            if(!item.is_number_integer()||item.get<std::uint64_t>()>=InvalidId||
               !seen.insert(item.get<Id>()).second)return false;
            ids.push_back(item.get<Id>());
        }
        return true;
    }
    bool Check(const Frame& f,Address goal,Json* evidence=nullptr,Json* preview=nullptr,
               const std::set<Id>* known=nullptr) const {
        if(ids.empty())return true;
        Roster automatic,selected;
        if(!automatic.Open(f,goal))return false;
        if(preview&&known)m56::joint::projection(*preview,*known,automatic.attackers,automatic.defenders,false);
        for(Id id:ids){
            if(!diplomacy::Known(f.base,f.country,id))return false;
            const auto other=diplomacy::relations::Country(f.base,id);
            if(!other)return false;
            const bool occupied=automatic.attackers.contains(id)||automatic.defenders.contains(id);
            const auto result=occupied?0:Verdict(f,other);
            if(result!=2){
                if(evidence){
                    (*evidence)["attacker_country_id"]=id;
                    if(result==1)Explain(f,other,*evidence);
                    else (*evidence)["invitation_reason"]=occupied?"automatic_participant":"invitation_unavailable";
                }
                return false;
            }
        }
        if(!selected.Open(f,goal,ids))return false;
        if(preview&&known)m56::joint::projection(*preview,*known,selected.attackers,selected.defenders,true);
        return std::ranges::all_of(ids,[&](Id id){
            return selected.attackers.contains(id)&&!selected.defenders.contains(id);
        });
    }
};
}
