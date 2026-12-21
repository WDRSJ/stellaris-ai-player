namespace {
struct Scope {
    Motion law;
    Ptr type{};
    Refs linked;
    Ledger ledger;
    FocusState focus;
    bool Open(const Frame& f,const Request& p,Ptr visibleType=0){
        if(!Profile(f.b,p.which)||f.Member()==(p.which==Join))return false;
        if(Membership(p.which))return true;
        if(p.which==Focus)return focus.Open(f,p,type,law);
        if(Ballot(p.which)||p.which==Propose){
            Refs subjects;
            if(!Roster(f.actor+nation::subjects,subjects)||!LinkedSubjects(f.b,f.world,f.c,subjects,linked))return false;
        }
        if(p.which==Propose){
            // A previously verified catalog row may be passed only by
            // the read-only browser. Each submission rebuilds the list.
            if(visibleType){type=visibleType;return engine::DefinitionKey(type)==p.key;}
            return SelectType(f,p,type);
        }
        const bool queued=f.Queued(p.resolution),current=f.Current(p.resolution);
        if(!(p.which==Borrow?(queued||current):p.which==EndSession?current:queued)||
           !law.Open(f.b,p.resolution))return false;
        type=law.type;
        if(p.which==Withdraw&&law.sponsor!=f.c)return false;
        if(p.which==Borrow&&!ledger.Open(f,p.resolution))return false;
        return true;
    }
    const char* Conflict(const Frame& f,const Request& p)const{
        if(p.which==Focus&&focus.already)return "focus_resolution_already_active";
        if(Ballot(p.which)&&law.Vote(f.c)==p.which-Support)return "vote_already_recorded";
        if(p.which==Freeze&&law.freeze==f.hours)return "freeze_already_recorded";
        if(p.which==Borrow){
            Ledger trial=ledger;
            if(!trial.Apply(p))return "favors_or_resolution_capacity_insufficient";
        }
        return nullptr;
    }
};
struct Order {
    Ptr b{},at{};
    unsigned which{};
    explicit Order(Ptr image):b(image){}
    Order(const Order&)=delete;
    Order& operator=(const Order&)=delete;
    ~Order(){Release();}
    void Release()noexcept{
        const auto object=std::exchange(at,Ptr{});
        if(!object||which>=layouts.size()||Pointer(object)!=b+layouts[which].table)return;
        __try{reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+layouts[which].release)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    template<class T> void Put(Ptr field,T value)noexcept{
        std::memcpy(reinterpret_cast<void*>(at+field),&value,sizeof(value));
    }
    bool Init(const Frame& f,const Request& p,const Scope& scope)noexcept{
        if(at||!Profile(b,p.which))return false;
        which=p.which;
        __try{
            at=reinterpret_cast<Ptr(*)()>(b+layouts[which].factory)();
            if(!at||Pointer(at)!=b+layouts[which].table)return false;
            if(which==Propose){
                if(!scope.type||!Is(at+proposal::type,Ptr{})||!Is(at+proposal::country,InvalidId)||
                   !Is(at+proposal::target,InvalidId)||!Is(at+proposal::target+4,std::uint8_t{}))return false;
                Put(proposal::type,scope.type);Put(proposal::country,f.c);
                Put(proposal::target,p.target.id);Put(proposal::target+4,p.target.tag);
                return true;
            }
            if(!Is(at+0x20,InvalidId))return false;
            if(which==Focus){
                if(!scope.type||!Is(at+focusCommand::type,Ptr{}))return false;
                Put(focusCommand::country,f.c);Put(focusCommand::type,scope.type);
                return true;
            }
            if(Membership(which)){
                Put(0x20,f.c);
                if(which==Join)Put(0x24,static_cast<std::uint8_t>(f.Empire()));
                return true;
            }
            if(!Is(at+0x24,InvalidId)||(Ballot(which)&&!Is(at+0x28,std::uint8_t{})))return false;
            Put(0x20,p.resolution);Put(0x24,f.c);
            return which!=Borrow||FillFavors(b,at+0x28,p.favors);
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
bool Matches(const Frame& f,const Request& p,const Scope& scope,Ptr at){
    if(!at||Pointer(at)!=f.b+layouts[p.which].table)return false;
    if(p.which==Focus)return FocusRole(f)&&Is(at+focusCommand::country,f.c)&&
        Is(at+focusCommand::type,scope.type)&&engine::DefinitionKey(scope.type)==p.key;
    if(p.which==Propose){
        Target target;
        return Is(at+proposal::country,f.c)&&Is(at+proposal::type,scope.type)&&
            target.Open(at+proposal::target)&&target==p.target&&Is(at+proposal::target+4,p.target.tag);
    }
    if(Membership(p.which))return Is(at+0x20,f.c)&&(p.which==Leave||Is(at+0x24,std::uint8_t(f.Empire())));
    if(!Is(at+0x20,p.resolution)||!Is(at+0x24,f.c)||
       (Ballot(p.which)&&!Is(at+0x28,std::uint8_t{})))return false;
    if(p.which==Borrow){
        Credits found;
        Id total{};
        if(!ReadFavors(at+0x28,found,total,MaxCredits)||found!=p.favors||total!=p.total)return false;
    }
    return Resolution(f.b,p.resolution)==scope.law.object;
}
#include "galactic_price.inc"
#include "galactic_weights.inc"
bool Check(const Frame& f,const Request& p,const Scope& scope,Order& order,J& quote,bool detail){
    quote.update({{"action",Actions[p.which]},{"arguments",p.Args()},{"native_valid",nullptr},{"selectable",false}});
    if(p.which==Propose||Ballot(p.which)){
        quote["subject_rights_verified"]=true;
        quote["linked_subject_count"]=scope.linked.size();
    }
    if(!order.Init(f,p,scope)||!Matches(f,p,scope,order.at)){
        quote["reason"]="community_command_unavailable";return false;
    }
    const auto valid=order.Check();
    if(valid<0){
        quote["reason"]="native_community_check_unavailable";return false;
    }
    quote["native_valid"]=valid==1;
    if(detail&&Priced(p.which))quote["price"]=Price(f,p,scope,order);
    if(detail&&p.which==Borrow&&valid==1&&!scope.Conflict(f,p)){
        Weight weight;
        if(weight.ReadBallots(f,scope.law,order.at+0x28))quote["weight"]=weight.Row(true);
    }
    if(!valid){
        quote["reason"]="native_community_action_rejected";
        if(detail&&engine::semantic_detail::Profile(f.b)){
            choice_message::Buffer msg(f.b);
            if(order.Check(&msg.data)==0){
                auto text=msg.text();
                if(!text.empty())quote["native_explanation"]=std::move(text);
            }
        }
        return false;
    }
    if(const auto conflict=scope.Conflict(f,p)){
        quote["reason"]=conflict;return false;
    }
    if(!Matches(f,p,scope,order.at)||!f.Stable()){
        quote["reason"]="community_state_changed";return false;
    }
    quote["selectable"]=true;
    return true;
}
}
bool Decode(Ptr b,Ptr command,Id c,J& request){
    if(!b||!command||c==InvalidId)return false;
    Frame f;Request p;Scope scope;
    const auto vt=Pointer(command);
    while(p.which<layouts.size()&&b+layouts[p.which].table!=vt)++p.which;
    if(!Profile(b,p.which)||!f.Open(b,c))return false;
    if(p.which==Propose||p.which==Focus){
        const auto type=Pointer(command+(p.which==Focus?focusCommand::type:proposal::type));
        Id index{};
        dt::Registry catalog;
        if(!type||!catalog.Open(b,Types)||!Read(type+8,index)||catalog.At(index)!=type||
           (p.which==Propose&&!p.target.Open(command+proposal::target))||!catalog.Stable())return false;
        p.key=catalog.Name(index);
    }else if(!Membership(p.which)){
        if(!Read(command+0x20,p.resolution)||p.resolution==InvalidId)return false;
        if(p.which==Borrow&&(!ReadFavors(command+0x28,p.favors,p.total,MaxCredits)||!p.total))return false;
    }
    if(!scope.Open(f,p)||scope.Conflict(f,p)||!Matches(f,p,scope,command)||!f.Stable())return false;
    request=p.Args();
    return true;
}
bool Prepare(Ptr b,Id c,const J& request,Ptr& command){
    Frame f;Request p;Scope scope;
    if(command||!p.Parse(request)||!f.Open(b,c)||!f.paired||!f.Stable(true)||!scope.Open(f,p))return false;
    Order order(b);J quote,decoded;
    if(!Check(f,p,scope,order,quote,false)||!Decode(b,order.at,c,decoded)||decoded!=request||!f.Stable(true))return false;
    command=std::exchange(order.at,Ptr{});
    return true;
}
