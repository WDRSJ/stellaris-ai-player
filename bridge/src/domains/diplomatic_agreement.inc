// The ordinary diplomatic action factory owns the embedded CAgreement.
// BFD060 and the two native setters below operate on that private copy only.
// Never edit a country, the manager's agreement or the script definitions.
namespace contracts=subject_details::detail;
constexpr Kind ContractKinds[]{{da::Negotiate,da::NegotiateToken},{da::Demand,da::DemandToken},{da::Request,da::RequestToken}};
const Kind* ContractKind(std::string_view name) noexcept {
    for(const auto& entry:ContractKinds)if(name==entry.key)return &entry;
    return nullptr;
}
struct ContractApi {
    Address base,action;
    bool Preset(Address preset,Id subject,Id owner,bool& shown) const noexcept {
        // 12EDEA3..12EDEEF. Order is subject, then overlord.
        __try {
            shown=dt::Is(preset+0x231,std::uint8_t{})&&dt::Is(preset+0x71,std::uint8_t{})&&
                reinterpret_cast<bool(*)(Address,Id,Id)>(base+0x5D7460)(preset,subject,owner);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Reset(Address preset) const noexcept {
        __try {
            reinterpret_cast<void(*)(Address,Address)>(base+0xBFD060)(action,preset);
            return !preset||Pointer(action+da::TermData+0x70)==preset;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Write(Address term,Address value,bool resource,std::int64_t rate) const noexcept {
        __try {
            if(resource)reinterpret_cast<void(*)(Address,Address,std::int64_t)>(base+0x88F380)(action+da::TermData,value,rate);
            else reinterpret_cast<void(*)(Address,Address,Address)>(base+0x88F310)(action+da::TermData,term,value);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    struct Bounds {bool visible{},selectable{};std::int64_t low{},high{};};
    bool Inspect(Address term,Address value,bool resource,Bounds& out) const noexcept {
        // 173B990, 175FDF9 and C2AC7A/C2B11A: visibility, potential and
        // validity are distinct. Limits depend on the edited agreement.
        const auto contract=action+da::Agreement;
        __try {
            using Check=bool(*)(Address,Address);
            out.visible=reinterpret_cast<Check>(base+0x5D2400)(term,contract)&&
                reinterpret_cast<Check>(base+0x5D2F60)(value,contract);
            if(!out.visible)return true;
            out.selectable=reinterpret_cast<bool(*)(Address,Address,void*)>(base+0x5D3060)(value,contract,nullptr);
            if(!resource)return true;
            using Limit=std::int64_t*(*)(Address,std::int64_t*,Address);
            return reinterpret_cast<Limit>(base+0x5D4C90)(value,&out.low,contract)==&out.low&&
                reinterpret_cast<Limit>(base+0x5D4F60)(value,&out.high,contract)==&out.high&&out.low<=out.high;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};

struct ContractEditor {
    const Pair& p;
    const Kind& kind;
    const Proposal& proposal;
    ContractApi api;
    dt::Registry terms,values,presets,resources;
    Address source{},selected{};
    Id owner{},subject{},sourceId{engine::InvalidId},changed{};
    std::int64_t step{};
    bool switchable{};
    json initial;
    ContractEditor(const Pair& pair,const Kind& k,const Proposal& command)
        :p(pair),kind(k),proposal(command),api{pair.base,command.action} {}
    bool Existing() const noexcept {return kind.key==da::Negotiate;}
    bool Open() {
        if(Pointer(api.action)!=p.base+da::Table(kind.key)||
           !da::Parties(api.action,p.country,p.target,kind.key,owner,subject)||
           !terms.Open(p.base,glob::TGameDatabase_CAgreementTermDatabase_pInstance)||
           !values.Open(p.base,glob::TGameDatabase_CAgreementTermValueDatabase_pInstance)||
           !presets.Open(p.base,glob::TGameDatabase_CAgreementPresetDatabase_pInstance)||
           !resources.Open(p.base)||!Read(p.base+0x3397280,step)||step<=0||step>dt::Scale)return false;
        if(Existing()) {
            if(!contracts::ActivePair(p.base,owner,subject,sourceId,source)||
               !Read(source+sdk::ent::CAgreement::date_changed,changed)||
               !da::Terms(p.base,source+sdk::ent::CAgreement::term_data,initial,false))return false;
        } else {
            // Same first allowed, visible preset that 5D72E0 would choose.
            // Guard against its null-object fallback before calling BFD060.
            for(Id i=0;i<presets.count;++i) {
                const auto candidate=presets.At(i);bool available{};
                if(!candidate||!api.Preset(candidate,subject,owner,available))return false;
                if(available){selected=candidate;break;}
            }
            if(!selected)return false;
        }
        if(!api.Reset(selected))return false;
        selected=Pointer(api.action+da::TermData+0x70);
        std::string key;std::uint8_t allow{};
        if(!da::Name(presets,selected,key)||!Read(selected+0x233,allow)||allow>1||
           (Existing()&&initial.at("agreement_preset")!=key))return false;
        switchable=allow!=0;
        return true;
    }
    bool Stable(Address type) const {
        Id a{},b{};
        if(!proposal.Matches(p,type)||Pointer(api.action)!=p.base+da::Table(kind.key)||
           !da::Parties(api.action,p.country,p.target,kind.key,a,b)||a!=owner||b!=subject||
           Pointer(api.action+da::TermData+0x70)!=selected||!dt::Is(p.base+0x3397280,step)||
           !terms.Stable()||!values.Stable()||!presets.Stable()||!resources.Stable()||Find(p.base,kind)!=type)return false;
        if(!Existing())return true;
        Id ref{};Address current{};json before;
        return contracts::ActivePair(p.base,owner,subject,ref,current)&&ref==sourceId&&current==source&&
            dt::Is(source+sdk::ent::CAgreement::date_changed,changed)&&
            da::Terms(p.base,source+sdk::ent::CAgreement::term_data,before,false)&&before==initial;
    }
    bool Presets(json& data) const {
        json list=json::array();
        for(Id i=0;i<presets.count;++i) {
            const auto option=presets.At(i);
            if(!option)return false;
            if(!switchable&&selected!=option)continue;
            bool shown{};
            if(!api.Preset(option,subject,owner,shown))return false;
            if(!shown)continue;
            auto key=presets.Name(i);
            if(key.empty())return false;
            auto name=engine::Localize(p.base,key);
            list.push_back({{"agreement_preset",key},{"selected",option==selected},
                {"localized_name",name.empty()?json(nullptr):json(name)}});
        }
        data["agreement_presets"]=std::move(list);
        return true;
    }
    bool Type(Address term,Address value,Id& type) const noexcept {
        // Type 3 is the UI's specialist preset selector. Hidden ancillary
        // terms belong to the preset, never to the user's free edits.
        return term&&value&&Pointer(value+0x80)==term&&Read(term+0x80,type)&&type<=2&&
            dt::Is(term+0x160,std::uint8_t{})&&dt::Is(term+0x71,std::uint8_t{})&&dt::Is(value+0x71,std::uint8_t{});
    }
    bool Choices(json& data) const {
        json discrete=json::object(),rates=json::object();
        for(Id i=0;i<values.count;++i) {
            const auto value=values.At(i);
            if(!value)return false;
            const auto term=Pointer(value+0x80);
            Id type{};
            if(!Type(term,value,type))continue;
            ContractApi::Bounds limits;
            if(!api.Inspect(term,value,type==2,limits))return false;
            if(!limits.visible)continue;
            std::string name;
            const auto key=values.Name(i);
            if(key.empty()||!da::Name(terms,term,name))return false;
            json row={{"term_value",key},{"selectable",limits.selectable}};
            auto label=engine::Localize(p.base,key);
            if(!label.empty())row["localized_name"]=std::move(label);
            if(type==2) {
                json keys;
                if(rates.contains(key)||!da::ResourceKeys(resources,value,keys)||keys.empty())return false;
                row.update({{"term",name},{"resource_keys",std::move(keys)},{"min_raw",limits.low},
                    {"max_raw",limits.high},{"increment_raw",step}});
                rates[key]=std::move(row);
            } else {
                row["discrete_number"]=type==1;
                discrete[name].push_back(std::move(row));
            }
        }
        data["discrete_term_options"]=std::move(discrete);
        data["resource_term_options"]=std::move(rates);
        return true;
    }
    void Summary(json& data) const {
        data["owner_country_id"]=owner;
        data["subject_country_id"]=subject;
        data["requires_agreement_id"]=Existing();
        data["requires_agreement_preset"]=!Existing();
        data["preset_change_allowed"]=switchable;
        data["resource_fraction_denominator"]=dt::Scale;
        data["resource_increment_raw"]=step;
        data["positive_resource_payer"]="subject";
        data["negative_resource_payer"]="overlord";
        if(Existing()) {
            data["agreement_id"]=sourceId;
            data["source_changed_hours_raw"]=changed;
            data["prior_agreement_terms"]=initial;
        }
    }
    const char* Apply(const json& draft,json& data) {
        if(!draft.is_object()||draft.contains("agreement_id")!=Existing()||
           draft.size()!=std::size_t(Existing())+draft.contains("agreement_preset")+
               draft.contains("discrete_terms")+draft.contains("resource_terms_raw"))return "agreement_fields";
        if(Existing()&&(!draft.at("agreement_id").is_number_integer()||draft.at("agreement_id")!=sourceId))
            return "current_agreement_id_required";
        if(draft.contains("agreement_preset")) {
            const auto& key=draft.at("agreement_preset");
            if(!key.is_string()||!dt::Key(key.get_ref<const std::string&>()))return "agreement_preset_key";
            Id i{};
            const auto preset=presets.Resolve(key.get_ref<const std::string&>(),i);
            if(!preset)return "unknown_agreement_preset";
            if(preset!=selected) {
                bool allowed{};
                if(!switchable||!api.Preset(preset,subject,owner,allowed)||!allowed)
                    return "agreement_preset_not_offered";
                if(!api.Reset(preset))return "native_agreement_preset_unavailable";
                selected=preset;
            }
        }else if(!Existing())return "agreement_preset_required";
        struct Change {Address term,value;Id order;std::int64_t rate;bool resource;std::string key;};
        std::vector<Change> changes;
        for(const auto field:{"discrete_terms","resource_terms_raw"}) {
            if(!draft.contains(field))continue;
            const auto& entries=draft.at(field);
            if(!entries.is_object()||entries.size()>dt::MaxItems)return "agreement_clause_map";
            const bool resource=std::string_view(field)=="resource_terms_raw";
            for(const auto& [key,option]:entries.items()) {
                if(!dt::Key(key))return "agreement_clause_key";
                Id i{},j{},type{};Address term{},value{};std::int64_t rate{};
                if(resource) {
                    if(!option.is_number_integer()||option< -dt::Scale||option>dt::Scale)return "resource_fraction_raw";
                    rate=option.get<std::int64_t>();
                    value=values.Resolve(key,i);term=value?Pointer(value+0x80):0;
                    json members;
                    if(!Type(term,value,type)||type!=2||!Read(term+8,j)||terms.At(j)!=term||
                       !da::ResourceKeys(resources,value,members)||members.empty())return "resource_term_not_offered";
                } else {
                    if(!option.is_string()||!dt::Key(option.get_ref<const std::string&>()))return "agreement_term_value_key";
                    term=terms.Resolve(key,j);
                    value=values.Resolve(option.get_ref<const std::string&>(),i);
                    if(!Type(term,value,type)||type==2)return "discrete_term_value_mismatch_or_hidden";
                }
                changes.push_back({term,value,i,rate,resource,key});
            }
        }
        std::sort(changes.begin(),changes.end(),[](const auto& x,const auto& y){return x.order<y.order;});
        for(const auto& edit:changes)
            if(!api.Write(edit.term,edit.value,edit.resource,edit.rate))return "agreement_private_editor_unavailable";
        // Validate the combination after all edits. A clause may depend on
        // another edited clause, irrespective of the JSON property order.
        for(const auto& edit:changes) {
            ContractApi::Bounds limits;
            if(!api.Inspect(edit.term,edit.value,edit.resource,limits))return "agreement_rule_readback_unavailable";
            if(!limits.visible||!limits.selectable) {
                data["unavailable_term"]=edit.key;
                return "agreement_term_unavailable_for_combination";
            }
            if(edit.resource&&(edit.rate<limits.low||edit.rate>limits.high||
               (edit.rate!=limits.low&&edit.rate!=limits.high&&edit.rate%step))) {
                data["unavailable_term"]=edit.key;
                data["allowed_range"]={{"min_raw",limits.low},{"max_raw",limits.high},{"increment_raw",step}};
                return "agreement_resource_outside_current_range_or_increment";
            }
        }
        return nullptr;
    }
};

bool AgreementMenu(const Pair& p,std::string_view name,Address type,bool detail,json& row) {
    const auto kind=ContractKind(name);
    Proposal proposal{Functions(p.base)};
    bool visible{};Id flags{};
    if(!kind||!da::EditorProfile(p.base)||!p.Safe()||Find(p.base,*kind)!=type||
       !Read(type+0x660,flags)||(flags&0x200000)||!proposal.Prepare(p,type)||!proposal.Matches(p,type)||
       !proposal.Offered(visible)||!proposal.Matches(p,type))return false;
    if(!visible&&!detail)return true;
    const auto label=engine::Localize(p.base,std::string(name));
    row={{"action",name},{"target_country_id",p.target},{"localized_name",label.empty()?json(nullptr):json(label)},
        {"empire_applicable",visible},{"native_visible",visible},{"native_valid",nullptr},
        {"requires_draft","agreement"},{"engine_supported",true},{"submission_supported",true},
        {"sp_submission_supported",true},{"mp_submission_supported",true},{"cost",nullptr},{"cost_complete",false},
        {"currently_available",visible?json(nullptr):json(false)},{"availability_state",visible?"requires_draft":"unavailable"}};
    if(!visible){row["reason"]="not_offered";return true;}
    ContractEditor editor(p,*kind,proposal);
    if(!editor.Open()) {
        row["reason"]="agreement_source_or_editor_unavailable";
        row["submission_supported"]=false;row["readback_complete"]=false;
        return false;
    }
    editor.Summary(row);
    if(detail) {
        json current;
        if(!editor.Presets(row)||!editor.Choices(row)||!da::Offer(p.base,proposal.action,p.country,p.target,name,current)) {
            row["readback_complete"]=false;
            row["reason"]="agreement_menu_incomplete";
            return false;
        }
        row["initial_draft"]=std::move(current);
    }
    if(!editor.Stable(type)){row=nullptr;return false;}
    row["readback_complete"]=true;
    return true;
}

// C2AAD0/C2E6D0 serialize the embedded contract, including inherited values.
// The generation and change date belong to the active source, not the new
// private agreement's placeholder id. Bind them on both peers before Execute.
bool DecodeAgreement(Address b,Address action,Id c,Id target,const Kind& kind,json& args) {
    if(!da::EditorProfile(b)||!action||!Pointer(action+0x40)||Pointer(action+0x40)!=Find(b,kind))return false;
    json contract;
    if(!da::Offer(b,action,c,target,kind.key,contract,false))return false;
    if(kind.key==da::Negotiate) {
        Address at{};Id id{},date{};
        if(!contracts::ActivePair(b,contract.at("owner_country_id").get<Id>(),contract.at("subject_country_id").get<Id>(),id,at)||
           !Read(at+sdk::ent::CAgreement::date_changed,date))return false;
        contract["agreement_id"]=id;contract["source_changed_hours_raw"]=date;
        json source,draft;
        const bool current=da::Specialization(b,at,id,source);
        const bool copy=da::Specialization(b,action+da::Agreement,id,draft);
        if(current&&copy) {
            contract["source_specialization"]=source.at("subject_specialization");
            contract["draft_specialization"]=draft.at("subject_specialization");
        }
    }
    args={{"action",kind.key},{"target_country_id",target},{"agreement",std::move(contract)}};
    return true;
}

Result AgreementDraft(const Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr,json* wire=nullptr) {
    auto fail=[&](const char* reason,Result status=Result::Rejected){data["reason"]=reason;return status;};
    data={{"country_id",p.country},{"target_country_id",p.target},{"quote_only",!submit},
        {"submission_supported",false},{"sp_submission_supported",false},{"mp_submission_supported",false},
        {"cost",nullptr},{"cost_complete",false},{"cost_scope","native_proposal_upfront_only"},
        {"currently_available",false},{"native_valid",nullptr},{"submitted",false},
        {"completion_confirmed",false},{"proposal_accepted",nullptr},{"agreement_effect_observed",nullptr}};
    if(!args.is_object()||args.size()!=3||!args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("action")||!args.at("action").is_string()||!args.contains("agreement"))return fail("agreement_fields");
    const auto kind=ContractKind(args.at("action").get_ref<const std::string&>());
    if(!kind)return fail("unknown_agreement_action");
    data["action"]=kind->key;
    if(!Available(p.base)||!da::EditorProfile(p.base)||!p.Safe())return fail("agreement_profile_or_pair_unavailable",Result::Unavailable);
    const auto type=Find(p.base,*kind);
    Proposal proposal{Functions(p.base)};
    bool potential{},valid{};Id flags{};
    if(!type||!Read(type+0x660,flags)||(flags&0x200000)||!proposal.Prepare(p,type)||!proposal.Matches(p,type)||
       !proposal.Offered(potential)||!proposal.Matches(p,type))return fail("agreement_factory_unavailable",Result::Unavailable);
    data["empire_applicable"]=potential;
    data["auto_accepted"]=(flags&0x100)!=0;
    if(!potential)return fail("agreement_action_not_offered");
    ContractEditor editor(p,*kind,proposal);
    if(!editor.Open())return fail("agreement_source_or_editor_unavailable",Result::Unavailable);
    editor.Summary(data);
    if(const auto reason=editor.Apply(args.at("agreement"),data)) {
        if(!submit&&editor.Stable(type))data["menu_complete"]=editor.Presets(data)&&editor.Choices(data);
        return fail(reason);
    }
    json native,detail;
    if(!editor.Stable(type)||!DecodeAgreement(p.base,proposal.action,p.country,p.target,*kind,native)||
       !MatchAgreementRequest(args,native)||!da::Offer(p.base,proposal.action,p.country,p.target,kind->key,detail)||
       da::Identity(detail)!=da::Identity(native.at("agreement")))return fail("native_agreement_terms_mismatch");
    if(!submit)data["menu_complete"]=editor.Presets(data)&&editor.Choices(data);
    data["agreement"]=std::move(detail);
    const bool sizeOk=args.dump().size()<=dt::MaxPairedDraftBytes&&native.dump().size()<=dt::MaxPairedDraftBytes;
    data["paired_draft_byte_limit"]=dt::MaxPairedDraftBytes;
    const bool specialtyKnown=!editor.Existing()||native.at("agreement").contains("draft_specialization");
    if(editor.Existing()) {
        data["specialization_readback_complete"]=specialtyKnown;
        if(specialtyKnown)data["source_specialization"]=native.at("agreement").at("source_specialization");
    }
    data["submission_supported"]=!p.paired||(sizeOk&&specialtyKnown);
    data["sp_submission_supported"]=true;
    data["mp_submission_supported"]=sizeOk&&specialtyKnown;
    auto intact=[&]{
        json after;
        return editor.Stable(type)&&DecodeAgreement(p.base,proposal.action,p.country,p.target,*kind,after)&&after==native;
    };
    if(!proposal.Check(potential,valid)||!intact())return fail("agreement_validation_unavailable",Result::Unavailable);
    data["native_valid"]=valid;
    data["empire_applicable"]=potential;
    if(!potential)return fail("agreement_action_not_offered");
    if(!valid&&engine::semantic_detail::Profile(p.base)) {
        choice_message::Buffer why(p.base);
        if(proposal.Explain(&why.data)&&intact()) {
            auto message=why.text();
            if(!message.empty())data["native_explanation"]=std::move(message);
        }
    }
    data["cost"]=Price(p.base,proposal);
    data["cost_complete"]=data["cost"].is_object();
    if(!valid)return fail("native_agreement_validation_rejected");
    if(!data["cost"].is_object())return fail("agreement_quote_unavailable",Result::Unavailable);
    if(!submit&&!(flags&0x100))Acceptance(p,proposal,type,data);
    if(p.paired&&!sizeOk)return fail("paired_agreement_evidence_too_large");
    if(p.paired&&!specialtyKnown)return fail("paired_agreement_specialization_unverified");
    if(!ControlledProposal(p.base,reinterpret_cast<Address>(proposal.command),p.country)||!intact())
        return fail("agreement_terms_or_participants_changed");
    data["currently_available"]=true;
    if(!submit)return Result::Unavailable;
    if(p.paired) {
        if(!detach||*detach||!wire)return fail("paired_command_transport_required");
        *wire=std::move(native);
        *detach=reinterpret_cast<Address>(proposal.command);proposal.command=nullptr;
        return Result::Submitted;
    }
    const auto probe=diplomatic_receipts::dispatch.lock();
    if(!probe||probe->actor!=p.country||probe->recipient!=p.target||probe->key!=kind->key||
       probe->incoming||probe->sent||probe->sourceAgreement!=editor.sourceId||!probe->Live())
        return fail("agreement_receipt_identity_unavailable",Result::Unavailable);
    probe->agreement=da::Identity(native.at("agreement"));
    return proposal.Run();
}
