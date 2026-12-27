#pragma once

#include "domains/extra_fleet.hpp"
#include "domains/fleet_composition.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace ai_player::fleet_templates {
using namespace extra_fleet;
namespace create = sdk::cmd::create_new_fleet_template_command;
namespace copy = sdk::cmd::copy_fleet_template_command;
namespace overwrite = sdk::cmd::overwrite_fleet_template_command;
namespace destroy = sdk::cmd::destroy_fleet_template_command;
static_assert(create::country == 0x20 && create::is_human_request == 0x24 &&
    copy::country == 0x20 && copy::template_ == 0x24 && destroy::template_ == 0x20 &&
    destroy::country == 0x24 && overwrite::country == 0x20 && overwrite::fleet_template == 0x24 &&
    ent::CCountry::fleet_template_manager == 0x2A40 && ent::CFleetTemplate::is_edited_by_human == 0x98);

using Registry = std::set<Id>;
using Counts = std::map<fleet_composition::Key,Id>;
struct Model {
    Ptr object{};
    Id id{InvalidId}, fleet{InvalidId}, queued{}, desired{};
    Counts counts;
    bool manual{};
};
struct Before {
    Ptr actor{};
    Registry registry;
    Model source;
    Counts installed;
};

// F7759E..F775AC adds to the actor's template manager even when there
// is no attached fleet. Never treat a template database index as ownership.
inline bool Owned(Ptr base, Id country, Ptr actor, Registry& result) {
    if (!authority::Actor(base,country,actor)) return false;
    const auto at = actor + ent::CCountry::fleet_template_manager + 0x10;
    Ptr data{};
    Id count{};
    if (!Read(at,data) || !Read(at+12,count) || count>65536 || (count && !data)) return false;
    for (Id i=0; i<count; ++i) {
        Id id{};
        if (!Read(data+4*i,id) || id==InvalidId || !result.insert(id).second) return false;
    }
    return Matches(at+12,count) && Pointer(at)==data && authority::Actor(base,country,actor);
}
inline bool Inspect(Ptr base,Id country,const Registry& registry,Id id,Model& out) {
    if (!registry.contains(id)) return false;
    const auto object = Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,id);
    Id fleet{};
    if (!object || !Read(object+ent::CFleetTemplate::fleet,fleet)) return false;
    fleet_composition::Frame frame;
    frame.model = id;
    if (!fleet_composition::TemplateRows(base,country,fleet,frame)) return false;
    if (fleet!=InvalidId) {
        const auto ref = Resolve(base,db::CFleet,rt::CFleet_id,fleet);
        Id flags{};
        if (ref) {
            if (!Read(ref+ent::TFleetFlags::killed,flags)) return false;
            if (flags & Killed) fleet = InvalidId;
            else if (!authority::OwnFleet(base,country,fleet) || !Matches(ref+ent::CFleet::fleet_template,id)) return false;
        } else {
            Snapshot gone;
            gone.id = fleet;
            if (!Retired(base,gone)) return false;
            fleet = InvalidId;
        }
    }
    out = {object,id,fleet,frame.queued,frame.desired,{},frame.manual};
    for (const auto& [key,row]:frame.rows) out.counts[key] = row.desired;
    return true;
}
enum Change : unsigned { Create, Copy, Overwrite, Destroy };
inline constexpr Layout definitions[]{
    {"create_fleet_template",create::kSpec,0x78A5B0,0x1EE2B60,0x7D158B4828EC8348ULL,
        0x1267C00,0x1EE2BC0,0x1EE2C30,0x2D158B4828EC8348ULL},
    {"copy_fleet_template",copy::kSpec,0xB64F70,0x1EE2C90,0x8348574154415340ULL,
        0x160ECC0,0x1EE2E60,0x1EE2ED0,0x8B4820EC83485340ULL},
    {"overwrite_fleet_template",overwrite::kSpec,0xB64F70,0xB65340,0x74894808245C8948ULL,
        0xB6BBB0,0xB64EC0,0xB64F30,0x8B4820EC83485340ULL},
    {"destroy_fleet_template",destroy::kSpec,0x1EE2FA0,0x1EE2F10,0x4C014772D1158B48ULL,
        0x1EE3FB0,0x1EE3050,0x1EE30C0,0x8B4820EC83485340ULL}
};
inline bool InputId(const J& id) {
    return id.is_number_integer() && id.get<std::uint64_t>() < InvalidId;
}
inline const char* Prerequisite(Change change,const Model& model) {
    // UI 160950E..160960D submits DisbandFleets first, then destroys
    // the template. Do not inject that destructive side effect into a
    // template-only request. Publish each native order separately.
    if (change==Destroy && model.fleet!=InvalidId) return "disband_attached_fleet_first";
    if (change==Overwrite && model.fleet==InvalidId) return "no_attached_fleet";
    return nullptr;
}

template<Change K>
struct Edit {
    inline static constexpr Layout layout=definitions[K];
    inline static constexpr auto Action=layout.action;
    inline static constexpr Ptr Check=layout.check,Run=layout.run,RunBytes=layout.runBytes;
    inline static constexpr Ptr Owner=K==Destroy ? destroy::country : copy::country;
    inline static constexpr Ptr Target=K==Destroy ? destroy::template_ : copy::template_;
    struct cmd { static constexpr Ptr kVtableRva=layout.spec.vtable_rva; };
    using Command=native_setting::Command<cmd::kVtableRva,layout.spec.factory_rva,0x1CAFD0,Check,Run>;
    using State=Before;

    static bool Profile(Ptr base) noexcept {
        const Ptr table=base+cmd::kVtableRva;
        if (!base || Pointer(table)!=base+0x1CAFD0 || Pointer(table+0x40)!=base+Check ||
            Pointer(table+0x48)!=base+Run || Pointer(table+0x50)!=base+layout.token ||
            Pointer(table+0xA0)!=base+layout.writer || Pointer(table+0xA8)!=base+layout.reader ||
            Pointer(base+layout.token)!=(0xCCCCC300000000B8ULL | (Ptr(layout.spec.token)<<8)) ||
            Pointer(base+layout.spec.factory_rva)!=0x28B928EC8348ULL ||
            Pointer(base+0x1CAFD0)!=0x8D4820EC83485340ULL || Pointer(base+Check)!=layout.checkBytes ||
            !m56::effects::entry(base,Run,RunBytes)) return false;
        if constexpr (K==Create || K==Copy) {
            if (Pointer(base+0xF775A2)!=0x4800000098B88840ULL) return false;
            if constexpr (K==Create) return Pointer(base+0x1EE2BB5)==0xC48348FF094946E8ULL &&
                Pointer(base+0x126854E)==0x8B48D233012440C6ULL;
            return Pointer(base+0x1EE2CEE)==0x158B48FF09480DE8ULL && Pointer(base+0x1EE2DB8)==0xEB00000558B08944ULL;
        }
        if constexpr (K==Destroy) return Pointer(base+0x1EE2F9A)==0x5340CCFF094FE1E9ULL &&
            Pointer(base+0xF78062)==0x8B014B8D02184880ULL && Pointer(base+0xF78019)==0x158B48FFFC8E42E8ULL;
        return Pointer(base+0xB65390)==0x158B48FF6C477BE8ULL && Pointer(base+0xB6544B)==0xC38348003DA150E8ULL;
    }
    static bool Valid(const J& p) {
        return p.is_object() && p.size()==(K==Create?2u:3u) && p.contains("action") && p.at("action")==Action &&
            p.contains("commit") && p.at("commit")==true &&
            (K==Create || (p.contains("template_id") && InputId(p.at("template_id"))));
    }
    static bool Fill(Command& owner,Id country,Id id) noexcept {
        if (!owner.allocate() || !Matches(owner.value+Owner,InvalidId)) return false;
        __try {
            *reinterpret_cast<Id*>(owner.value+Owner)=country;
            if constexpr (K==Create) {
                // 126854E identifies requests originating in the fleet manager.
                *reinterpret_cast<Byte*>(owner.value+create::is_human_request)=1;
            } else {
                if (id==InvalidId || !Matches(owner.value+Target,InvalidId)) return false;
                *reinterpret_cast<Id*>(owner.value+Target)=id;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static bool Decode(Ptr base,Id country,Ptr at,J& p) {
        if (!at || country==InvalidId || Pointer(at)!=base+cmd::kVtableRva || !Matches(at+Owner,country)) return false;
        p={{"action",Action},{"commit",true}};
        if constexpr (K==Create) {
            Byte manual{};
            return Read(at+create::is_human_request,manual) && manual==1;
        } else {
            Id id{};
            if (!Read(at+Target,id) || id==InvalidId) return false;
            p["template_id"]=id;
        }
        return true;
    }
    static std::optional<Before> Capture(Ptr base,Id country,const J& p) {
        if (!Valid(p) || !Profile(base)) return {};
        Before state;
        state.actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
        if (!Owned(base,country,state.actor,state.registry)) return {};
        if constexpr (K!=Create) {
            const auto id=p.at("template_id").get<Id>();
            if (!Inspect(base,country,state.registry,id,state.source) || Prerequisite(K,state.source)) return {};
        }
        if constexpr (K==Overwrite) {
            fleet_composition::Frame frame;
            if (!fleet_composition::Capture(base,country,state.source.fleet,frame) ||
                !frame.templateReadable || frame.model!=state.source.id) return {};
            for (const auto& h:frame.hulls) ++state.installed[{h.design,h.stage}];
        }
        return state;
    }
    static bool Prepare(Ptr base,Id country,const J& p,Ptr& command,J& out) {
        if (command || !Valid(p) || !Profile(base)) return false;
        const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
        Registry registry;
        Model model;
        if (!Owned(base,country,actor,registry)) return false;
        if constexpr (K!=Create) {
            if (!Inspect(base,country,registry,p.at("template_id").get<Id>(),model)) {
                out["reason"]="template_unavailable"; return false;
            }
            if (const auto reason=Prerequisite(K,model)) {
                out["reason"]=reason;
                if (model.fleet!=InvalidId) out["fleet_id"]=model.fleet;
                return false;
            }
        }
        Command probe{base};
        J decoded;
        if (!Fill(probe,country,model.id) || !Decode(base,country,probe.value,decoded) || decoded!=p) return false;
        if (const auto valid=probe.valid(); valid!=1) {
            out["reason"]=valid==0 ? "native_template_rejected" : "native_validation_unavailable";
            return false;
        }
        command=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr base,Id country,const J& p,const Before& before,J& out) {
        if (!Valid(p) || (K!=Create && before.source.id!=p.at("template_id"))) return false;
        Registry after;
        if (!Owned(base,country,before.actor,after)) return false;
        if constexpr (K==Copy || K==Create) {
            if (after.size()!=before.registry.size()+1) return false;
            Id id=InvalidId;
            for (const auto ref:after) if (!before.registry.contains(ref)) {
                if (id!=InvalidId) return false;
                id=ref;
            }
            Model made;
            if (!Inspect(base,country,after,id,made) || made.fleet!=InvalidId || !made.manual ||
                made.queued || made.counts!=before.source.counts) return false;
            out["created_template_id"]=id;
        } else if constexpr (K==Overwrite) {
            Model model;
            if (after!=before.registry || !Inspect(base,country,after,before.source.id,model) ||
                model.object!=before.source.object || model.fleet!=before.source.fleet ||
                model.counts!=before.installed || model.queued) return false;
            out["template_overwritten"]=true;
            out["fleet_id"]=model.fleet;
            out["desired_count"]=model.desired;
        } else {
            if (before.registry.size()!=after.size()+1 || after.contains(before.source.id) ||
                !std::includes(before.registry.begin(),before.registry.end(),after.begin(),after.end())) return false;
            out["template_removed"]=true;
        }
        if constexpr (K!=Create) out["template_id"]=before.source.id;
        if constexpr (K==Destroy || K==Overwrite) {
            // F78019 invokes the native queue cleanup on destruction. Do
            // not turn disappearance of a row into proof of a full refund.
            out["previous_queued_count"]=before.source.queued;
            if (before.source.queued) out["payment_recheck_required"]=true;
        }
        out.update({{"action",Action},{"completion_scope",Action},{"country_id",country},
            {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr base,Id country,const J& args,J& out,const std::function<bool()>& live) {
        if (!Valid(args)) { out={{"submitted",false}}; return "invalid_request"; }
        return native_setting::Execute<Command>(base,country,args,out,live,Prepare,Capture,Result);
    }
};

inline bool ValidRead(const J& p) {
    for (const auto& [key,value]:p.items()) {
        if (key=="offset" || key=="limit") continue;
        if (key=="role" && value=="templates") continue;
        if (key=="detail" && value.is_boolean()) continue;
        if (key=="template_id" && InputId(value)) continue;
        return false;
    }
    return p.contains("role");
}
template<Change K>
inline void Choice(Ptr base,Id country,const Model& model,J& row) {
    using Op=Edit<K>;
    if (!Op::Profile(base)) return;
    const auto key=std::string("can_")+Op::Action;
    if (const auto reason=Prerequisite(K,model)) {
        row[key]=false;
        row[key+"_reason"]=reason;
        return;
    }
    typename Op::Command probe{base};
    if (!Op::Fill(probe,country,model.id)) return;
    const auto valid=probe.valid();
    if (valid>=0) row[key]=valid==1;
}
inline J Page(Ptr base,Id country,const J& p,Id offset,Id limit) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    Registry registry;
    if (!limit || !Owned(base,country,actor,registry)) return nullptr;
    const bool selected=p.contains("template_id"), idle=Idle(base);
    J page={{"country_id",country},{"offset",offset},{"role","templates"}};
    auto rows=J::array();
    std::size_t total=registry.size();
    if (selected) {
        const auto id=p.at("template_id").get<Id>();
        if (!registry.contains(id)) return nullptr;
        const auto ref=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,id);
        Id fleet{};
        fleet_composition::Frame frame;
        frame.model=id;
        if (!ref || !Read(ref+ent::CFleetTemplate::fleet,fleet) ||
            !fleet_composition::TemplateRows(base,country,fleet,frame)) return nullptr;
        page["template_id"]=id;
        total=frame.rows.size();
        std::size_t index=0;
        for (const auto& [key,row]:frame.rows) {
            if (index++<offset) continue;
            if (rows.size()>=limit) break;
            rows.push_back({{"design_id",key.first},{"stage_index",key.second},
                {"desired",row.desired},{"queued",row.queued}});
        }
    } else {
        if (idle) Choice<Create>(base,country,{},page);
        std::size_t index=0;
        for (const auto id:registry) {
            if (index++<offset) continue;
            if (rows.size()>=limit) break;
            Model model;
            J row={{"template_id",id}};
            if (!Inspect(base,country,registry,id,model)) row["unavailable_reason"]="template_state_unreadable";
            else {
                row.update({{"fleet_id",fleet_composition::ref(model.fleet)},{"manual_template",model.manual},
                    {"desired_count",model.desired},{"queued_count",model.queued},{"design_count",model.counts.size()}});
                if (idle) {
                    Choice<Copy>(base,country,model,row);
                    Choice<Overwrite>(base,country,model,row);
                    Choice<Destroy>(base,country,model,row);
                }
            }
            rows.push_back(std::move(row));
        }
    }
    const auto end=offset+rows.size();
    page.update({{"total_count",total},{"returned_count",rows.size()},{"has_more",end<total},
        {"next_offset",end<total?J(end):J(nullptr)}});
    page[selected?"designs":"templates"]=std::move(rows);
    return page;
}
} // namespace ai_player::fleet_templates

namespace ai_player {
using create_fleet_template=fleet_templates::Edit<fleet_templates::Create>;
using copy_fleet_template=fleet_templates::Edit<fleet_templates::Copy>;
using overwrite_fleet_template=fleet_templates::Edit<fleet_templates::Overwrite>;
using destroy_fleet_template=fleet_templates::Edit<fleet_templates::Destroy>;
}
