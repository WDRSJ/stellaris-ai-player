// CMarket 4.6.2. Use the market screen's resource filters (A0B1A5/B4),
// CMarket's full order quote (1EDC3F6 / 1EDC739) and slot 8 of the same
// concrete command for both previews and writes. No quote changes game state.
namespace exchange {
using Raw=std::int64_t;
constexpr Raw unit=100000;
constexpr Ptr tradeTable=0x25239f0,monthlyTable=0x25239b8;
constexpr std::array factories{cmd::market_buy_resource_command::kFactoryRva,cmd::market_sell_resource_command::kFactoryRva,
    cmd::add_monthly_trade_command::kFactoryRva,cmd::update_monthly_trade_command::kFactoryRva,cmd::remove_monthly_trade_command::kFactoryRva};
constexpr std::array verbs{"market_trade","market_trade","monthly_trade_add","monthly_trade_update","monthly_trade_remove"};
constexpr std::array sides{"buy","sell"};
struct Trade {
    Ptr vt{},resource{};
    Id side{},country{};
    bool operator==(const Trade&)const=default;
};
struct Monthly {
    Ptr vt{};
    Trade trade;
    Id amount{},price{},id{InvalidId};
    bool operator==(const Monthly&)const=default;
};
static_assert(sizeof(Trade)==0x18&&sizeof(Monthly)==0x30&&offsetof(Monthly,id)==SMonthlyTradeData::id&&
              offsetof(Trade,country)==STradeData::country&&CGameState::market==0x950&&CMarket::monthly_trades==0x60);
using Orders=std::map<Id,Monthly>;
bool handles(unsigned k){return k>=TradeBuy&&k<=TradeRemove;}
Kind kind(const J& p){
    auto verb=p.value("action","");
    if(verb=="market_trade")return p.value("trade_side","")=="sell"?TradeSell:TradeBuy;
    if(verb=="monthly_trade_add")return TradeAdd;
    if(verb=="monthly_trade_update")return TradeUpdate;
    if(verb=="monthly_trade_remove")return TradeRemove;
    return Proposal;
}
void normalize(J& p){
    if((kind(p)==TradeAdd||kind(p)==TradeUpdate)&&!p.contains("price"))p["price"]=0;
}
bool ready(unsigned k){
    return handles(k)&&localProfile(k)&&Pointer(base+layouts[k].table)==base+(k>=TradeAdd?0xb66110:0x78e020)&&
        Pointer(base+factories[k-TradeBuy])==(k>=TradeAdd?0x50b928ec8348ULL:0x40b928ec8348ULL)&&
        Pointer(base+0xa0acf0)==0x74894808245c8948ULL&&Pointer(base+0x9b8190)==0x74894808245c8948ULL&&
        Pointer(base+0xa0b1a5)==0x74c084fffffb46e8ULL&&Pointer(base+0xa0b210)==0x6c894808245c8948ULL&&
        Pointer(base+0x1edc402)==0xe800b6b2bf158d48ULL&&Pointer(base+0x1edceb9)==0x48014bad70158b48ULL&&
        Pointer(base+0x8e21a1)==0x6b11c6d1e109b848ULL&&Pointer(base+0x8e2210)==0x8348574156415540ULL;
}
bool paired(){
    for(unsigned k=TradeBuy;k<=TradeRemove;++k)if(!mine(k)||!ready(k))return false;
    return true;
}
bool visible(Ptr market,Ptr def,Ptr who,Id c)noexcept{
    using Filter=bool(*)(Ptr,Ptr,Ptr,Id,void*);
    __try{
        return reinterpret_cast<Filter>(base+0xa0acf0)(market,def,who,2,nullptr)&&
               reinterpret_cast<bool(*)(Ptr,Id)>(base+0x9b8190)(def,c);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Book {
    Ptr state{},market{},defs{},who{};
    Id count{},country{},maxLots{};
    std::string currency;
    bool open(Id c){
        state=world();who=actor(c);country=c;
        market=Pointer(state+CGameState::market);
        auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
        defs=Pointer(db+sdk::rt::TGameDatabase_items);count=get(db+sdk::rt::TGameDatabase_count);
        // The price currency is a runtime CString passed to the resource
        // database at 1EDC402, not the first resource or a fixed energy key.
        currency=engine::String(base+0x2a476c8+0x10);
        Raw bound{};
        if(!state||!market||!defs||!count||count>65536||!authority::Actor(base,c,who)||currency.empty()||
           !Read(base+0x3397c30,bound)||bound<unit||bound/unit>INT32_MAX)return false;
        maxLots=static_cast<Id>(bound/unit);
        return find(currency)!=0;
    }
    bool valid(Ptr def)const{
        const auto i=get(def+8);
        return def&&i<count&&Pointer(defs+i*sizeof(Ptr))==def;
    }
    Ptr find(std::string_view key)const{
        if(key.empty())return 0;
        for(Id i=0;i<count;++i){
            auto def=Pointer(defs+i*sizeof(Ptr));
            if(def&&get(def+8)==i&&engine::DefinitionKey(def)==key)return def;
        }
        return 0;
    }
    bool listed(Ptr def)const{
        Raw amount{},price{};
        return valid(def)&&Read(def+0x190,amount)&&amount>0&&Read(def+0x198,price)&&price>0&&
               engine::DefinitionKey(def)!=currency&&visible(market,def,who,country);
    }
    bool monthly(Orders& orders)const{
        const auto field=market+CMarket::monthly_trades;
        const auto rows=Pointer(field);const auto n=get(field+12);
        if(n>65536||(n&&!rows))return false;
        for(Id i=0;i<n;++i){
            auto at=rows+i*sizeof(Monthly);
            if(get(at+0x1c)!=country)continue;
            Monthly m;
            if(!Read(at,m)||m.vt!=base+monthlyTable||m.trade.vt!=base+tradeTable||m.trade.country!=country||
               m.trade.side>1||!valid(m.trade.resource)||m.id>INT32_MAX||!orders.emplace(m.id,m).second)return false;
        }
        return get(field+12)==n&&Pointer(field)==rows&&world()==state&&Pointer(state+CGameState::market)==market;
    }
};
#include "market_observer.inc"
// The local market window can belong to another empire. Follow the same
// country rule and full-generation cache as CMarket's pricing branch.
int galactic(const Book& b)noexcept{
    static_assert(CMarket::galactic_market_access==0x90&&CMarket::enabled==0x140);
    const auto rules=Pointer(base+0x3357a00);
    if(!rules||Pointer(base+0x629840)!=0x74894808245c8948ULL||Pointer(base+0xa0b47d)!=0x74c084ffc1e3bee8ULL||
       Pointer(base+0xa0b4cb)!=0xc7950f4101023c83ULL)return -1;
    bool permission{};
    __try{permission=reinterpret_cast<bool(*)(Ptr,Id,Ptr,void*)>(base+0x629840)(rules,0x50,b.who,nullptr);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    if(!permission)return 0;
    std::uint8_t enabled{};
    if(!Read(b.market+CMarket::enabled,enabled)||enabled>1)return -1;
    if(!enabled)return 0;
    Id n{},m{},country{},access{};
    const auto index=b.country&sdk::rt::TPdxRef_index_mask;
    if(!Read(b.market+0x11c,n)||!Read(b.market+0xa4,m)||n>0x1000000u||m>0x1000000u)return -1;
    if(index>=n||index>=m)return 0;
    const auto ids=Pointer(b.market+0x110),flags=Pointer(b.market+0x98);
    if(!ids||!flags||!Read(ids+index*4ull,country)||!Read(flags+index*4ull,access)||
       Pointer(b.market+0x110)!=ids||Pointer(b.market+0x98)!=flags||get(b.market+0x11c)!=n||get(b.market+0xa4)!=m)return -1;
    return country==b.country&&access==1?1:0;
}
// A0B647 applies the player's modifiers and the current minimum fee. Quote
// exactly one fixed-point unit to expose that rate without lot rounding.
bool fee(Ptr market,const Trade& trade,Raw& value)noexcept{
    if(Pointer(base+0xa0b680)!=0x6c894810245c8948ULL||Pointer(base+0xa0b647)!=0x848b4800000034e8ULL)return false;
    Raw adjusted{};
    __try{reinterpret_cast<void(*)(Ptr,Raw,const Trade*,Raw*)>(base+0xa0b680)(market,unit,&trade,&adjusted);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(adjusted<0)return false;
    value=trade.side?unit-adjusted:adjusted-unit;
    return true;
}
void attributes(const Book& b,const Trade& t,J& row){
    Raw lot{},nominal{},rate{};
    if(Read(t.resource+0x190,lot)&&lot>0&&Read(t.resource+0x198,nominal)&&nominal>0){
        row["base_price_raw"]=std::to_string(nominal);
        row["lot_raw"]=std::to_string(lot);
        row["batch_size"]=double(lot)/unit;
        row["unit_base_price"]=double(nominal)/double(lot);
    }
    if(fee(b.market,t,rate)){
        row["market_fee_raw"]=std::to_string(rate);
        row["market_fee_percent"]=100.0*double(rate)/unit;
    }
}

J describe(const Monthly& m){
    return {{"trade_id",m.id},{"resource_key",engine::DefinitionKey(m.trade.resource)},{"trade_side",sides[m.trade.side]},
            {"amount",m.amount},{"price",m.price}};
}
bool measure(Ptr market,const Trade& t,Raw amount,Raw& net,Raw& gross)noexcept{
    using Price=Raw*(*)(Ptr,Raw*,Raw,const Trade*,bool);
    __try{
        auto price=reinterpret_cast<Price>(base+0xa0b210);
        return price(market,&net,amount,&t,true)==&net&&net>0&&
               price(market,&gross,amount,&t,false)==&gross&&gross>0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool quote(const Book& book,const Trade& t,Id multiplier,J& row){
    Raw lot{},total{},gross{};
    if(!multiplier||multiplier>book.maxLots||!Read(t.resource+0x190,lot)||lot<=0||lot>INT64_MAX/multiplier)return false;
    auto amount=lot*multiplier;
    if(!measure(book.market,t,amount,total,gross))return false;
    // Both commands debit at full precision (8E2210), then credit via
    // 8E2070, which truncates positive receipts to whole units at 8E21A1.
    // Keep the market's fractional valuation separate from what changes hands.
    const Raw credit=t.side?total:amount;
    if(credit/unit>INT32_MAX)return false;
    const Raw delivered=credit/unit*unit;
    const Raw proceeds=t.side?delivered:total,goods=t.side?amount:delivered;
    const auto key=engine::DefinitionKey(t.resource);
    row["quoted_unit_price"]=double(total)/double(amount);
    row.update({{"resource_key",key},{"trade_side",sides[t.side]},{"currency_key",book.currency},{"multiplier",multiplier},
        {"lot_raw",std::to_string(lot)},{"amount_raw",std::to_string(goods)},{"total_raw",std::to_string(proceeds)},
        {"quoted_total_raw",std::to_string(total)},{"quoted_amount_raw",std::to_string(amount)},
        {"credit_rounding_loss_raw",std::to_string(credit-delivered)},{"credit_key",t.side?book.currency:key},
        {"amount",double(goods)/unit},{"total",double(proceeds)/unit},{"unit_price",goods?J(double(proceeds)/double(goods)):J(nullptr)},
        {"before_fee_raw",std::to_string(gross)},{"fee_raw",std::to_string(t.side?gross-total:total-gross)},
        {"cost_raw",{{book.currency,std::to_string(t.side?-proceeds:proceeds)},{key,std::to_string(t.side?goods:-goods)}}}});
    return true;
}
bool allocate(const Monthly& m,Id mult,Kind k,Ptr& command)noexcept{
    __try{
        command=reinterpret_cast<Ptr(*)()>(base+factories[k-TradeBuy])();
        if(!command||Pointer(command)!=base+layouts[k].table)return false;
        auto at=command+(k>=TradeAdd?0x28:0x20);
        if(Pointer(at)!=base+tradeTable||get(at+0x10)!=2||get(at+0x14)!=InvalidId)return false;
        if(k>=TradeAdd){
            if(Pointer(command+0x20)!=base+monthlyTable||get(command+0x48)!=InvalidId)return false;
            *reinterpret_cast<Monthly*>(command+0x20)=m;
        }else{
            *reinterpret_cast<Trade*>(at)=m.trade;
            *reinterpret_cast<Id*>(command+0x38)=mult;
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void release(Ptr cmd,Kind k)noexcept{
    __try{if(cmd&&Pointer(cmd)==base+layouts[k].table)
        reinterpret_cast<Ptr(*)(Ptr,unsigned)>(Pointer(Pointer(cmd)))(cmd,1);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
struct Preview {
    Kind k;
    Ptr cmd{};
    ~Preview(){release(cmd,k);}
};
int check(Ptr cmd,Kind k,void* text=nullptr)noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,void*)>(base+layouts[k].check)(cmd,text)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool validate(Ptr cmd,Kind k,J& out){
    auto ok=check(cmd,k);
    out["native_valid"]=ok>=0?J(bool(ok)):J(nullptr);
    if(ok==1)return true;
    out["reason"]=ok?"market_validation_unavailable":"market_native_rejection";
    if(!ok&&engine::semantic_detail::Profile(base)){
        choice_message::Buffer msg(base);
        if(!check(cmd,k,&msg.data)){
            auto text=msg.text();
            if(!text.empty())out["native_explanation"]=std::move(text);
        }
    }
    return false;
}
bool decode(Ptr cmd,Record& r){
    auto k=r.kind;
    Book book;
    if(!ready(k)||!book.open(r.country)||Pointer(cmd)!=base+layouts[k].table)return false;
    Monthly m;
    if(k>=TradeAdd){
        if(!Read(cmd+0x20,m)||m.vt!=base+monthlyTable)return false;
    }else if(!Read(cmd+0x20,m.trade))return false;
    const auto& t=m.trade;
    if(t.vt!=base+tradeTable||t.country!=r.country||t.side>1||!book.valid(t.resource))return false;
    J p={{"commit",true},{"action",verbs[k-TradeBuy]}};
    if(k<=TradeAdd){
        p["resource_key"]=engine::DefinitionKey(t.resource);p["trade_side"]=sides[t.side];
    }
    if(k<TradeAdd){
        auto mult=get(cmd+0x38);
        if(k!=TradeBuy+t.side||!mult||mult>book.maxLots)return false;
        p["multiplier"]=mult;
    }else{
        if(k==TradeAdd){
            if(m.id!=InvalidId)return false;
        }else{
            Orders orders;
            if(!book.monthly(orders)||!orders.contains(m.id))return false;
            const auto& prior=orders.at(m.id);
            if(prior.trade!=t||(k==TradeRemove&&prior!=m))return false;
            p["trade_id"]=m.id;
        }
        if(k!=TradeRemove){
            if(!m.amount||m.amount>INT32_MAX||m.price>INT32_MAX/m.amount)return false;
            p["amount"]=m.amount;p["price"]=m.price;
        }
    }
    r.method="set_domain_control";r.args=std::move(p);
    return true;
}
bool prepare(Id c,J& p,Ptr& out,J& details){
    auto k=kind(p);
    Book b;
    auto fail=[&](const char* why){details["reason"]=why;return false;};
    if(!yes(p,"commit")||!ready(k)||!b.open(c))return fail("market_profile_or_actor_unverified");
    Monthly m{base+monthlyTable};
    auto mult=num(p,"multiplier");
    if(k==TradeUpdate||k==TradeRemove){
        Orders orders;
        const auto id=num(p,"trade_id");
        if(!b.monthly(orders)||!orders.contains(id))return fail("own_monthly_trade_not_found");
        m=orders.at(id);
        // Optional assertions from an exact monthly quote are checked against
        // the current order on the game thread, then omitted from the native
        // payload. This command can change the amount/price, never its side.
        if(p.contains("resource_key")||p.contains("trade_side")||p.contains("currency_key")){
            if((p.contains("resource_key")&&p.at("resource_key")!=engine::DefinitionKey(m.trade.resource))||
               (p.contains("trade_side")&&p.at("trade_side")!=sides[m.trade.side])||
               (p.contains("currency_key")&&p.at("currency_key")!=b.currency)){
                details["current_trade"]=describe(m);
                details["currency_key"]=b.currency;
                return fail("monthly_trade_identity_mismatch");
            }
            p.erase("resource_key");p.erase("trade_side");p.erase("currency_key");
        }
    }else{
        auto side=p.value("trade_side","");
        if(side!="buy"&&side!="sell")return fail("invalid_trade_side");
        m.trade={base+tradeTable,b.find(p.value("resource_key","")),side=="sell"?1u:0u,c};
    }
    if(k!=TradeRemove&&!b.listed(m.trade.resource))return fail("resource_not_in_player_market");
    if(k<TradeAdd){
        if(!mult||mult>b.maxLots){details["max_multiplier"]=b.maxLots;return fail("market_multiplier_out_of_range");}
        if(!quote(b,m.trade,mult,details))details["cost_raw"]=nullptr;
    }else if(k!=TradeRemove){
        const Id amount=num(p,"amount"),price=num(p,"price");
        // A0C7DA / A0C852 multiply the two signed 32-bit UI quantities.
        if(!amount||amount>INT32_MAX||price>INT32_MAX/amount)return fail("monthly_amount_or_price_out_of_range");
        Raw lot{};
        if(!Read(m.trade.resource+0x190,lot)||lot<=0)return fail("market_lot_unavailable");
        if(lot<=INT64_MAX/b.maxLots&&amount*unit>lot*b.maxLots){
            details["maximum_monthly_amount"]=lot*b.maxLots/unit;
            return fail("monthly_amount_exceeds_market_limit");
        }
        if(k==TradeUpdate&&amount==m.amount&&price==m.price)return fail("monthly_trade_unchanged");
        m.amount=amount;m.price=price;
        // Update's slot 8 only checks membership. Apply the same country,
        // amount, converter and price constraints as an addition first.
        if(k==TradeUpdate){
            auto candidate=m;candidate.id=InvalidId;
            Preview add{TradeAdd};
            if(!ready(TradeAdd)||!allocate(candidate,0,TradeAdd,add.cmd))return fail("monthly_constraints_unavailable");
            if(!validate(add.cmd,TradeAdd,details))return false;
        }
    }
    if(!allocate(m,mult,k,out))return fail("market_payload_unavailable");
    Record decoded{c,InvalidId,0,out,k};
    if(!decode(out,decoded)||decoded.args!=p)return fail("market_arguments_or_order_changed");
    if(!validate(out,k,details))return false;
    if(k==TradeAdd||k==TradeUpdate)details["budget_observer"]=settlement::watch(b);
    return true;
}
struct State {
    Orders orders;
    Monthly order;
    J quote=J::object();
};
bool prior(Record& r,State& s,charge::Snapshot& balances){
    Book b;
    if(!b.open(r.country))return false;
    if(r.kind<TradeAdd){
        Trade t;
        if(!Read(r.identity+0x20,t)||!b.listed(t.resource))return false;
        quote(b,t,num(r.args,"multiplier"),s.quote);
        balances=charge::Read(base,b.state,r.country);
        return balances.balances.is_object()&&balances.balances.contains(b.currency)&&
            balances.balances.contains(r.args.at("resource_key").get<std::string>());
    }
    if(!b.monthly(s.orders)||!Read(r.identity+0x20,s.order))return false;
    if(r.kind==TradeAdd){
        s.order.id=get(b.market+CMarket::next_monthly_trade_item_id);
        return s.order.id<=INT32_MAX&&!s.orders.contains(s.order.id);
    }
    return s.orders.contains(s.order.id);
}
bool result(Record& r,const State& s,const charge::Snapshot& balances){
    Book b;
    if(!b.open(r.country))return false;
    auto& e=r.effect;
    e["action"]=r.args.at("action");
    if(r.kind<TradeAdd){
        e.update(s.quote);
        const auto after=charge::Read(base,b.state,r.country);
        const auto price=s.quote.value("cost_raw",J::object());
        const auto changes=charge::Compare(balances,after,price);
        const auto& actual=changes.at("stockpile_delta_raw");
        if(!actual.is_object())return false;
        const auto resource=r.args.at("resource_key").get<std::string>();
        const bool sell=r.kind==TradeSell;
        const auto& debitKey=sell?resource:b.currency;
        const auto& creditKey=sell?b.currency:resource;
        const Raw debit=std::stoll(actual.value(debitKey,"0")),credit=std::stoll(actual.value(creditKey,"0"));
        if(debit<=0||credit>0)return false;
        for(auto key:{"charge_matches_quote","stockpile_delta_raw","unquoted_delta_raw","charge_window"})
            if(changes.contains(key))e[key]=changes.at(key);
        if(price.empty())e["charge_matches_quote"]=nullptr;
        const bool rounded=price.contains(creditKey)&&price.at(creditKey)=="0";
        const bool credited=credit<0||(rounded&&credit==0);
        e["credit_rounded_to_zero"]=rounded;
        e["debit_confirmed"]=true;
        if(!credited)e["reason"]="market_credit_not_observed";
        e.update({{"resource_key",resource},{"trade_side",r.args.at("trade_side")},{"currency_key",b.currency},
            {"completed",credited},{"exchange_confirmed",credited},{"credit_received",credit<0},
            {"debit_raw",{{debitKey,std::to_string(debit)}}},
            {"credit_raw",{{creditKey,std::to_string(std::uint64_t{0}-static_cast<std::uint64_t>(credit))}}}});
        return true;
    }
    Orders after,expected=s.orders;
    if(!b.monthly(after))return false;
    const auto id=s.order.id;
    if(r.kind==TradeAdd&&get(r.identity+0x48)!=id)return false;
    if(r.kind==TradeRemove)expected.erase(id);
    else expected[id]=s.order;
    if(expected!=after||s.orders==after)return false;
    settlement::changed(b,id);
    e.update({{"trade_id",id},{"completed",true},{"other_monthly_trades_preserved",true},
        {"before",s.orders.contains(id)?describe(s.orders.at(id)):J(nullptr)},
        {"after",after.contains(id)?describe(after.at(id)):J(nullptr)},
        {"monthly_settlement_verified",false}});
    return true;
}
int canSettle(Ptr market,const Monthly& m)noexcept{
    if(!settlement::install()&&Pointer(base+0xa0c770)!=0x6c894810245c8948ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr,const Monthly*)>(base+0xa0c770)(market,&m)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void previewMonthly(const Book& b,const Monthly& m,J& row){
    Raw total{},gross{};
    auto amount=m.amount*unit;
    if(!m.amount||m.amount>INT32_MAX||m.price>INT32_MAX/m.amount||!measure(b.market,m.trade,amount,total,gross))return;
    auto units=total/unit+(total%unit!=0);
    row["current_total_raw"]=std::to_string(total);
    row["current_unit_price"]=double(total)/double(amount);
    row["current_budget_total"]=units;
    row["meets_price_now"]=!m.price||(m.trade.side?units>=m.amount*m.price:units<=m.amount*m.price);
    int eligible=canSettle(b.market,m);
    row["native_settlement_eligible_now"]=eligible<0?J(nullptr):J(eligible!=0);
}
J page(Id c,const J& p,bool single){
    Book b;
    auto fail=[](const char* why){return J{{"available",false},{"reason",why}};};
    if((!ready(TradeBuy)&&!ready(TradeSell)&&!ready(TradeAdd))||!b.open(c))return fail("market_profile_or_actor_unverified");
    for(const auto& [name,value]:p.items()){
        if(name!="limit"&&name!="offset"&&name!="market_view"&&name!="resource_key"&&name!="trade_side"&&
           name!="trade_id"&&name!="before_posting"&&name!="amount"&&name!="price"&&name!="multiplier")return fail("invalid_market_field");
    }
    const auto view=p.value("market_view",std::string(p.contains("trade_id")?"monthly":"all"));
    const auto tradeId=num(p,"trade_id");
    if((view!="history"&&view!="quotes"&&view!="monthly"&&view!="all")||
       (p.contains("trade_id")&&(tradeId>INT32_MAX||(view!="monthly"&&view!="history")))||
       (view!="history"&&p.contains("before_posting")))return fail("invalid_market_view");
    auto mult=p.contains("multiplier")?num(p,"multiplier"):1u;
    auto limit=p.contains("limit")?num(p,"limit"):16u;
    auto offset=p.contains("offset")?num(p,"offset"):0u;
    auto key=p.value("resource_key",""),side=p.value("trade_side","");
    if(!limit||limit>32||offset==InvalidId||(!side.empty()&&side!="buy"&&side!="sell"))return fail("invalid_market_filter");
    if(view=="history"){
        const auto before=num(p,"before_posting");
        if(offset||!key.empty()||!side.empty()||p.contains("amount")||p.contains("price")||p.contains("multiplier")||
           (p.contains("before_posting")&&(!before||before==InvalidId)))return fail("invalid_history_filter");
        return settlement::history(b,tradeId,before,limit);
    }
    const bool monthlyPreview=p.contains("amount");
    const bool exact=tradeId!=InvalidId;
    if(exact&&offset)return fail("exact_monthly_trade_requires_offset_zero");
    if((view=="monthly"&&(p.contains("multiplier")||(monthlyPreview&&!exact)))||
       (monthlyPreview&&(p.contains("multiplier")||(!exact&&(key.empty()||side.empty()))))||(!monthlyPreview&&p.contains("price")))
        return fail("monthly_quote_requires_resource_side_amount_without_multiplier");
    if(!mult||mult>b.maxLots)return {{"available",false},{"reason","market_multiplier_out_of_range"},{"max_multiplier",b.maxLots}};
    auto balances=charge::Read(base,b.state,c).balances;
    auto balance=[&](const std::string& k)->J{return balances.contains(k)?J(balances.at(k).dump()):J(nullptr);};
    auto storage=[&](Ptr definition,const std::string& k){
        const auto stored=balances.contains(k)?std::optional<Raw>(balances.at(k).get<Raw>()):std::nullopt;
        return ResourceStorage(base,b.who,definition,stored);
    };
    J rows=J::array(),monthly=J::array();
    Id count=0,orderCount=0;
    J rates=J::object();
    Id commodities{};
    for(Id i=0;view!="monthly"&&i<b.count;++i){
        auto def=Pointer(b.defs+i*sizeof(Ptr));
        if(!def)continue;
        auto resource=engine::DefinitionKey(def);
        if(resource.empty()||(!key.empty()&&resource!=key)||!b.listed(def))continue;
        ++commodities;
        for(Id j=0;j<2;++j){
            if(!side.empty()&&side!=sides[j])continue;
            if(count++<offset||rows.size()>=limit)continue;
            auto k=j?TradeSell:TradeBuy;
            Monthly m{base+monthlyTable,{base+tradeTable,def,j,c}};
            J args={{"action",monthlyPreview?"monthly_trade_add":"market_trade"},{"resource_key",resource},{"trade_side",sides[j]}};
            if(monthlyPreview){
                m.amount=num(p,"amount");m.price=p.contains("price")?num(p,"price"):0;
                args["amount"]=m.amount;args["price"]=m.price;
            }else args["multiplier"]=mult;
            J row={{"arguments",args},{"resource_key",resource},{"trade_side",sides[j]},
                {"stockpile_raw",balance(resource)},{"native_valid",nullptr}};
            row.update(storage(def,resource));
            attributes(b,m.trade,row);
            if(row.contains("market_fee_percent"))rates[sides[j]]=row.at("market_fee_percent");
            Preview preview{monthlyPreview?TradeAdd:k};
            if(monthlyPreview){
                auto checkArgs=args;checkArgs["commit"]=true;
                if(prepare(c,checkArgs,preview.cmd,row)||row.contains("native_explanation"))previewMonthly(b,m,row);
            }else{
                if(!quote(b,m.trade,mult,row))row["cost_raw"]=nullptr;
                if(!ready(k)||!allocate(m,mult,k,preview.cmd))row["reason"]="market_payload_unavailable";
                else validate(preview.cmd,k,row);
            }
            rows.push_back(std::move(row));
        }
    }
    Orders own;
    bool monthlyRead=view!="quotes"&&b.monthly(own);
    bool observing=monthlyRead&&!own.empty()&&settlement::watch(b);
    if(monthlyRead)for(const auto& [id,m]:own){
        if(exact&&id!=tradeId)continue;
        auto row=describe(m);
        if((!key.empty()&&row.at("resource_key")!=key)||(!side.empty()&&row.at("trade_side")!=side)){
            if(exact)return fail("monthly_trade_identity_mismatch");
            continue;
        }
        if(orderCount++<offset||monthly.size()>=limit)continue;
        row["remove_arguments"]={{"action","monthly_trade_remove"},{"trade_id",id}};
        row["price_condition"]=!m.price?"none":m.trade.side?"minimum_per_unit":"maximum_per_unit";
        row["last_budget_entry"]=observing?settlement::last(b,m):J(nullptr);
        // A0C7ED/A0C86F compare the rounded-up order total with amount*price.
        if(b.listed(m.trade.resource)){
            previewMonthly(b,m,row);
            attributes(b,m.trade,row);
        }
        if(exact){
            J removal={{"action","monthly_trade_remove"},{"commit",true},{"trade_id",id}};
            J removalProof=J::object();
            Preview remove{TradeRemove};
            row["can_remove"]=prepare(c,removal,remove.cmd,removalProof);
            if(removalProof.contains("reason"))row["remove_reason"]=removalProof.at("reason");
            if(monthlyPreview){
                J args={{"action","monthly_trade_update"},{"commit",true},{"trade_id",id},{"amount",num(p,"amount")},
                    {"price",p.contains("price")?num(p,"price"):0u}};
                Preview update{TradeUpdate};
                J proof={{"arguments",args},{"native_valid",nullptr}};
                const bool possible=prepare(c,args,update.cmd,proof);
                proof["can_update"]=possible;
                if(possible){
                    auto edited=m;edited.amount=num(args,"amount");edited.price=num(args,"price");
                    previewMonthly(b,edited,proof);
                }
                row["proposed_update"]=std::move(proof);
            }
        }
        monthly.push_back(std::move(row));
    }
    if(world()!=b.state||Pointer(b.state+CGameState::market)!=b.market||!authority::Actor(base,c,b.who))
        return fail("market_scope_changed");
    auto all=(std::max)(count,orderCount);
    J out={{"available",true},{"country_id",c},{"currency_key",b.currency},{"currency_stockpile_raw",balance(b.currency)},
        {"currency_storage",storage(b.find(b.currency),b.currency)},
        {"max_multiplier",b.maxLots},{"native_adapter",single||paired()},{"raw_scale",unit},{"offset",offset},
        {"limit",limit},{"row_count",count},{"rows",std::move(rows)},{"monthly_readable",monthlyRead},
        {"monthly_budget_observer",observing},
        {"monthly_count",monthlyRead?J(orderCount):J(nullptr)},{"monthly_trades",std::move(monthly)},
        {"next_offset",offset<all&&all-offset>limit?J(offset+limit):J(nullptr)}};
    const int access=galactic(b);
    out["is_galactic_market"]=access<0?J(nullptr):J(access==1);
    out["market_view"]=view;
    out["settlement_currency"]=b.currency;
    out["market_fee_by_side_percent"]=rates;
    if(rates.contains("buy")&&rates.contains("sell")&&rates.at("buy")==rates.at("sell"))out["market_fee_percent"]=rates.at("buy");
    if(view!="monthly")out["tradable_resources_count"]=commodities;
    if(view=="quotes")out["monthly_readable"]=nullptr;
    if(exact){
        out["trade_id"]=tradeId;
        out["trade_found"]=monthlyRead?J(orderCount==1):J(nullptr);
    }
    if(view!="monthly"&&!count&&!key.empty())out["reason"]="resource_not_in_player_market";
    return out;
}
}
