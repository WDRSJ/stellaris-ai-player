#include "domains/event_chains.hpp"
#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/space.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ai_player::event_chains {
namespace {
using engine::Pointer;
using engine::Read;
namespace ent=sdk::ent;
namespace log_fields=ent::CCountryEventManager;
constexpr auto Invalid=engine::InvalidId;
constexpr Address ChainDb=sdk::glob::TGameDatabase_CEventChainDatabase_pInstance;
constexpr Address ChainOfProject=0x620;
constexpr Id MaxRecords=8192;

bool Key(const std::string& key){
    return !key.empty()&&key.size()<=256&&key.find_first_of("\r\n\t")==key.npos&&key.find('\0')==key.npos;
}
template<class T> bool Same(Address at,T value){
    T observed{};
    return Read(at,observed)&&observed==value;
}
struct Span {
    Address data{};
    Id capacity{},count{};
    bool operator==(const Span&) const=default;
};
std::optional<Span> Array(Address at,Id max=MaxRecords){
    Span span{};
    if(!at||!Read(at,span)||span.count>max||span.count>span.capacity||(span.count&&!span.data))return {};
    return span;
}
bool Layout(Address image,Address actor){
    return image&&actor&&Pointer(actor+ent::CCountry::events)==image+0x2590F68&&
        Pointer(image+0x8E53D0)==0x6C894808245C8948ULL&&Pointer(image+0x8E4AC0)==0x74894808245C8948ULL&&
        Pointer(image+0x8E4A72)==0x48000029488F8B48ULL&&Pointer(image+0x8E6040)==0x01C0054818478B49ULL&&
        Pointer(image+0x153DE02)==0x5B20C48348114888ULL&&Pointer(image+0x154DC92)==0x5B20C48348104888ULL;
}
struct Chain {
    Address slot{},object{},definition{};
    Id id{Invalid};
    std::string key;
    std::uint8_t pinned{},tracked{};
    bool current(Address image)const{
        return Pointer(slot)==object&&Pointer(object)==image+0x2590FA8&&
            Pointer(object+ent::CActiveEventChain::event_chain)==definition&&
            Same(object+0x10,pinned)&&Same(object+0x11,tracked)&&Same(definition+0x71,std::uint8_t{})&&
            engine::DefinitionKey(definition)==key;
    }
    std::string token()const{return std::to_string(id);}
};

// 8E4A30 indexes the chain DB with the same ordinal used by both log commands.
// Resolve through that table and retain only entries actually active for C.
struct Roster {
    Address image{},actor{},db{},game{},manager{};
    Id country{Invalid};
    Span definitions{},active{};
    std::vector<Chain> all;
    std::map<Address,std::size_t> linked;
    const Chain* find(Address definition) const{
        auto found=linked.find(definition);
        return found==linked.end()?nullptr:&all[found->second];
    }
    bool open(Address base,Id id){
        image=base;country=id;game=Pointer(image+sdk::glob::g_CurrentGameState);
        actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id);
        db=Pointer(image+ChainDb);
        if(!game||!db||!authority::Actor(image,id,actor)||!Layout(image,actor))return false;
        manager=actor+ent::CCountry::events;
        const auto list=Array(manager+log_fields::event_chain),table=Array(db+0x58,262144);
        if(!list||!table||table->count<list->count)return false;
        active=*list;definitions=*table;
        std::set<std::string> keys;
        for(Id i=0;i<active.count;++i){
            Chain chain;
            chain.slot=active.data+sizeof(Address)*i;
            chain.object=Pointer(chain.slot);
            if(!chain.object||Pointer(chain.object)!=image+0x2590FA8)return false;
            chain.definition=Pointer(chain.object+ent::CActiveEventChain::event_chain);
            if(!chain.definition||!Read(chain.object+0x10,chain.pinned)||chain.pinned>1||
               !Read(chain.object+0x11,chain.tracked)||chain.tracked>1)return false;
            chain.key=engine::DefinitionKey(chain.definition);
            if(!Key(chain.key)||!keys.emplace(chain.key).second||!linked.emplace(chain.definition,all.size()).second)return false;
            all.push_back(std::move(chain));
        }
        if(!active.count)return current();
        for(Id i=0;i<definitions.count;++i){
            auto match=linked.find(Pointer(definitions.data+i*sizeof(Address)));
            if(match==linked.end())continue;
            auto& chain=all[match->second];
            if(chain.id!=Invalid)return false;
            chain.id=i;
        }
        return current();
    }
    bool current() const{
        if(Pointer(image+sdk::glob::g_CurrentGameState)!=game||Pointer(image+ChainDb)!=db||
           !authority::Actor(image,country,actor)||Array(manager+log_fields::event_chain)!=active||
           Array(db+0x58,262144)!=definitions)return false;
        for(const auto& chain:all){
            if(chain.id>=definitions.count||Pointer(definitions.data+chain.id*sizeof(Address))!=chain.definition||
               !chain.current(image))return false;
        }
        return true;
    }
};

struct Log {
    const Roster& roster;
    std::string filter;
    std::vector<Json> rows;
    std::set<std::string> gaps;
    bool found{};
    bool accepts(const Chain* chain)const{return filter.empty()||(chain&&chain->key==filter);}
    void gap(const char* text){gaps.emplace(text);}
    void add(const Chain* chain,const char* kind,const std::string& identity,Json row){
        if(!accepts(chain))return;
        if(rows.size()>=MaxRecords)return gap("event_log_row_limit");
        row.update({{"kind",kind},{"entry_token",std::string(kind)+"-"+identity},{"review_method","get_situations"}});
        if(chain){
            row["chain_key"]=chain->key;
            row["event_chain_id"]=chain->id;
        }
        rows.push_back(std::move(row));
    }
    // 8E6034 attaches the counter definition database to the active
    // instance. B4F7AD indexes its pointer table, B4F62F its signed values.
    // show_when_zero and max are read by 70E8C0. Suppress private zeroes.
    bool counters(const Chain& c){
        const auto at=c.object+0x190,types=c.definition+0x1C0;
        if(Pointer(at)!=roster.image+0x257D3F8||Pointer(at+0x20)!=types||
           Pointer(roster.image+0xB4F7AD)!=0xE0148B4A10468B48ULL||
           Pointer(roster.image+0x70E8E8)!=0x788B8D4844518D48ULL||
           Pointer(roster.image+0x70E8FC)!=0x888B8B4840418D4CULL)return false;
        const auto values=Array(at+0x10,1024),names=Array(types+0x10,1024);
        if(!values||!names||values->count!=names->count)return false;
        for(Id i=0;i<values->count;++i){
            const auto slot=names->data+i*sizeof(Address),definition=Pointer(slot);
            const auto valueAt=values->data+i*sizeof(std::int32_t);
            std::int32_t value{},maximum{};
            std::uint8_t showZero{};
            if(!definition||!Same(definition+8,i)||!Read(definition+0x40,maximum)||
               !Read(definition+0x44,showZero)||showZero>1||!Read(valueAt,value))return false;
            if(!value&&!showZero)continue;
            const auto key=engine::DefinitionKey(definition);
            if(!Key(key)||Pointer(slot)!=definition||!Same(valueAt,value))return false;
            add(&c,"event_counter",c.token()+"-"+std::to_string(i),{{"counter_key",key},{"counter_value",value},
                {"counter_max",maximum>0?Json(maximum):Json(nullptr)}});
        }
        return Array(at+0x10,1024)==values&&Array(types+0x10,1024)==names;
    }
    void contents(){
        for(const auto& c:roster.all){
            if(!accepts(&c))continue;
            found=true;
            add(&c,"event_chain",c.token(),{{"pinned",c.pinned!=0},{"tracked",c.tracked!=0}});
            const auto start=rows.size();
            if(!counters(c)){rows.resize(start);gap("chain_counters_unavailable");}
        }
        if(!filter.empty()&&!found)return;
        projects();points();missions();
    }
    void projects();
    void points();
    void missions();
    void describe(Json& row)const;
};

#include "event_chain_objects.inc"
}

#include "event_chain_commands.inc"

bool ReadArgument(const Json& args,const std::string& key,const Json& value){
    if(!args.contains("event_chains")||args.at("event_chains")!=true)return false;
    return key=="event_chains"||(key=="chain_key"&&value.is_string()&&Key(value.get_ref<const std::string&>()))||
        (key=="check_choices"&&value.is_boolean());
}

Json Page(Address image,Id country,const Json& args,Id offset,Id limit,bool authorized){
    Roster roster;
    Json result={{"country_id",country},{"event_chains",Json::array()},{"available",false},{"readback_complete",false},
        {"offset",offset},{"next_offset",nullptr},{"source","active_country_situation_log"}};
    if(!roster.open(image,country)){result["reason"]="active_event_chain_roster_unavailable";return result;}
    Log log{roster,args.value("chain_key","")};
    log.contents();
    const auto last=std::min<std::size_t>(log.rows.size(),std::size_t(offset)+limit);
    Json page=Json::array();
    for(std::size_t i=offset;i<last;++i){
        log.describe(log.rows[i]);
        if(log.rows[i].at("kind")=="event_chain"&&(!log.filter.empty()||args.value("check_choices",false)))
            Choices(roster,log.rows[i],authorized);
        page.push_back(std::move(log.rows[i]));
    }
    if(!roster.current()){result["reason"]="event_chain_roster_changed";return result;}
    result.update({{"available",true},{"readback_complete",log.gaps.empty()},{"incomplete_sources",log.gaps},
        {"event_chains",std::move(page)},{"observed_count",log.rows.size()},{"total_count",log.rows.size()},
        {"next_offset",last<log.rows.size()?Json(last):Json(nullptr)}});
    if(!log.filter.empty())result.update({{"chain_key",log.filter},{"chain_found",log.found}});
    return result;
}

Json Attention(Address image,Id country){
    Roster roster;
    if(!roster.open(image,country))return nullptr;
    Log log{roster,{}};
    log.contents();
    if(!roster.current())return nullptr;
    return {{"rows",std::move(log.rows)},{"complete",log.gaps.empty()}};
}

void LinkProject(Address image,Address actor,Address projectType,Json& row){
    if(!projectType||!Layout(image,actor)||Pointer(image+0x10F1039)!=0x4D00000620808B4CULL)return;
    const auto link=Pointer(projectType+ChainOfProject);
    if(!link)return;
    const auto at=actor+ent::CCountry::events+log_fields::event_chain;
    const auto active=Array(at);
    if(!active)return;
    for(Id i=0;i<active->count;++i){
        const auto slot=active->data+i*sizeof(Address),chain=Pointer(slot);
        if(!chain||Pointer(chain)!=image+0x2590FA8||Pointer(chain+ent::CActiveEventChain::event_chain)!=link)continue;
        const auto key=engine::DefinitionKey(link);
        if(Key(key)&&Same(link+0x71,std::uint8_t{})&&Array(at)==active&&Pointer(slot)==chain&&
            Pointer(projectType+ChainOfProject)==link)row["chain_key"]=key;
        return;
    }
}
}
