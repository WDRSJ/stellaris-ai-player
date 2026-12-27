#include "domains/event_options.hpp"
#include "domains/event_source.hpp"
#include "sdk/access.hpp"
#include "sdk/semantics.hpp"
#include <array>
#include <limits>
#include <string>

namespace ai_player::event_options {
namespace {
namespace fn=sdk::fn;
namespace rt=sdk::rt;
using J=nlohmann::json;
using CString=engine::detail::CString;
using engine::Read;
using engine::Pointer;
constexpr Id MaxOptions=64;
constexpr Ptr CheckRva=0xB2E8E0;
static_assert(sdk::kExeTimestamp==0x6B12A621 && rt::CEvent_options==0x620 &&
    rt::CPdxArray_data==8 && rt::CPdxArray_count==0x14 && rt::CEventOption_name==0);

// 4.6.2. Check the caller sites as well as the entry points. The ordinary
// selection command passes (scope, true, options, index, 0, nullptr).
struct Signature {Ptr rva,bytes;};
constexpr Signature profile[]={
    {0xAAC7F7,0x40000004EBB1B60FULL},{0xAACA81,0xAD3844FFF51B6AE8ULL},
    {0xAACA86,0x0F00000310AD3844ULL},{0xAACA9A,0xAE3845FFF51791E8ULL},
    {0xAACA9F,0x0F000006ACAE3845ULL},{0xAACAAC,0x01000000B8BE8341ULL},
    {0xAACEF6,0x750000000310BD80ULL},
    {fn::CEventOption_FindMatchingPotentialExclusiveOptionIndex,0x4C894810245C8948ULL},
    {fn::CEventOption_IsPotentialIgnoreExclusive,0x74894810245C8948ULL},
    {fn::CEventOption_IsAllowedSkipPotential,0x57565508245C8948ULL},
    {fn::CEventOption_GetName,0x74894810245C8948ULL},
    {fn::CEvent_GetTitle,0x74894808245C8948ULL},
    {fn::NEventWindowUtil_GetEventWindowDesc,0x4C8948182444894CULL},
    {fn::CString_Free,0x834820EC83485340ULL},
    {CheckRva,0x6C894808245C8948ULL},
    {0xB2E932,0x79C085FFFFFD59E8ULL},{0xB2E972,0x48DAEBFFFFFA49E8ULL},
    {0xAAD427,0xE8202454894401B2ULL},{0xAAD42E,0x75C084000814ADE8ULL},
    {0x11BB139,0x78C085FF973552E8ULL},{0x11BB1A5,0x74C084FF972C96E8ULL},
    {0x11B7E7B,0x178B48FF976540E8ULL},{0x11B7DC0,0x8B4890FF975A5BE8ULL},
    {0x11B6F65,0x8B4890FF845D16E8ULL},{0x11B72ED,0x8B4890FFFFE6CEE8ULL}
};

struct Calls {
    int (*exclusive)(Ptr,bool,Ptr);
    bool (*potential)(Ptr,Ptr,bool,bool);
    bool (*allowed)(Ptr,Ptr);
    bool (*check)(Ptr,bool,Ptr,int,int,void*);
    CString* (*title)(Ptr,CString*,Ptr);
    CString* (*description)(CString*,Ptr,Ptr);
    CString* (*name)(Ptr,CString*,Ptr);
    Ptr free;
    using Preview=CString*(*)(Ptr,CString*,Ptr,bool,int,bool);
    Preview preview{};
    using SitePreview=CString*(*)(CString*,Ptr,bool,Ptr,int,Ptr,bool);
    SitePreview sitePreview{};
};
// The primary option tooltip uses 11B9081 -> 9FD840 -> B2CC40 with
// (event, out, live_scope, debug, index, includeEffects). B2CCAD always
// checks primary. The separate R9 flag is saved at B2CDC5 and gates
// AI weighting and scope traces at B2D301. Do not request debug output.
Calls::Preview preview(Ptr b)noexcept{
    return Pointer(b+0x11b9081)==0x8b4890ff8447bae8ULL&&
        Pointer(b+0x9fd840)==0x83485708245c8948ULL&&Pointer(b+0x9fd88f)==0x5c8b480012f3ace8ULL&&
        Pointer(b+fn::CEventOption_GetDescForOptionAtIndex)==0x6c894808245c8948ULL&&
        Pointer(b+0xb2cdc0)==0x4c884410245c8948ULL&&Pointer(b+0x9fd856)==0x4cc08548d9b60f45ULL&&
        Pointer(b+0xb2ccad)==0x1c29e8cd8b4801b2ULL&&Pointer(b+0xb2cce2)==0x24448d4cceb60f45ULL&&
        Pointer(b+0xb2cdc5)==0x4c894820244c8844ULL&&Pointer(b+0xb2d163)==0x000000d8adb60f44ULL&&
        Pointer(b+0xb2d301)==0xc48b4d7674ed8445ULL&&Pointer(b+0xb2d360)==0x8b48900000006be8ULL?
        reinterpret_cast<Calls::Preview>(b+0x9fd840):nullptr;
}
Calls Native(Ptr b) noexcept {
    return {
        reinterpret_cast<decltype(Calls::exclusive)>(b+fn::CEventOption_FindMatchingPotentialExclusiveOptionIndex),
        reinterpret_cast<decltype(Calls::potential)>(b+fn::CEventOption_IsPotentialIgnoreExclusive),
        reinterpret_cast<decltype(Calls::allowed)>(b+fn::CEventOption_IsAllowedSkipPotential),
        reinterpret_cast<decltype(Calls::check)>(b+CheckRva),
        reinterpret_cast<decltype(Calls::title)>(b+fn::CEvent_GetTitle),
        reinterpret_cast<decltype(Calls::description)>(b+fn::NEventWindowUtil_GetEventWindowDesc),
        reinterpret_cast<decltype(Calls::name)>(b+fn::CEventOption_GetName),
        b+fn::CString_Free,nullptr,nullptr
    };
}

struct Options {
    Ptr at{},data{};
    Id count{};
    std::array<Ptr,MaxOptions> entries{};
    bool Open(Ptr event) noexcept {
        if (!event || event>UINTPTR_MAX-0x638) return false;
        at=event+rt::CEvent_options;
        if (!Read(at+rt::CPdxArray_count,count) || !count || count>MaxOptions ||
            !Read(at+rt::CPdxArray_data,data) || !data || data>UINTPTR_MAX-16*count) return false;
        // Shared-pointer entries are 16 bytes. Do not evaluate a partial
        // array, even when only a single option was requested.
        for (Id i=0;i<count;++i) {
            auto& option=entries[i];
            if (!Read(data+16*i,option) || !option || option>UINTPTR_MAX-0x4F0) return false;
        }
        return true;
    }
    bool Stable() const noexcept {
        Id n{};
        if (!Read(at+rt::CPdxArray_count,n) || count!=n || Pointer(at+rt::CPdxArray_data)!=data) return false;
        for (Id i=0;i<count;++i) if (entries[i]!=Pointer(data+16*i)) return false;
        return true;
    }
};

enum class Result { Unknown, No, Yes, Special, Rejected };
struct Selection {
    const Calls& api;
    Ptr scope;
    bool primary;
    bool spy{};
    Options options{};
    int exclusive=-1;
    bool Open(Ptr event) noexcept {
        if (!scope || !options.Open(event)) return false;
        if(spy)return options.Stable();
        __try {exclusive=api.exclusive(scope,primary,options.at);}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
        return exclusive>=-1 && exclusive<static_cast<int>(options.count) && options.Stable();
    }
    Result Visible(Id index) const noexcept {
        if (index>=options.count) return Result::No;
        // B2E690 already tested the exclusive option's potential. The
        // ordinary predicate deliberately excludes all exclusive options.
        if (exclusive>=0) return static_cast<Id>(exclusive)==index?Result::Yes:Result::No;
        // 1454232..1454242 invokes IsPotentialIgnoreExclusive once per
        // original index with flags (true,false) for operation chapters.
        __try {return api.potential(options.entries[index],scope,primary,!spy)?Result::Yes:Result::No;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return Result::Unknown;}
    }
    Result Allowed(Id index,bool site=false) const noexcept {
        const Ptr option=options.entries[index];
        std::uint8_t special{};
        if (!Read(option+0x4EB,special) || special>1) return Result::Unknown;
        __try {
            if (!api.allowed(option,scope)) return Result::No;
            if(!site&&!api.check(scope,true,options.at,static_cast<int>(index),0,nullptr))return Result::Rejected;
            return special?Result::Special:Result::Yes;
        } __except(EXCEPTION_EXECUTE_HANDLER) {return Result::Unknown;}
    }
};

enum class Field { Title, Description, Name, Tooltip, SiteTooltip, SpyArchive };
bool BuildText(const Calls& api,Field field,Ptr object,Ptr scope,CString* out,Id index) noexcept {
    __try {
        if (field==Field::Title) return api.title(object,out,scope)==out;
        if (field==Field::Description) return api.description(out,object,scope)==out;
        if (field==Field::Tooltip)return api.preview&&index<MaxOptions&&api.preview(object,out,scope,false,int(index),true)==out;
        if (field==Field::SiteTooltip||field==Field::SpyArchive){
            const auto owner=Pointer(object+0x5d0);
            return api.sitePreview&&index<MaxOptions&&api.sitePreview(out,scope,false,
                object+rt::CEvent_options,int(index),owner?owner+0x60:0,field!=Field::SpyArchive)==out;
        }
        return api.name(object+rt::CEventOption_name,out,scope)==out;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
std::optional<std::string> RawText(const Calls& api,Field field,Ptr object,Ptr scope,Id index) {
    struct Buffer {
        Ptr free;
        CString raw{};
        bool built{};
        ~Buffer() noexcept {
            if (built && raw.text.capacity>15) engine::detail::FreeName(free,&raw);
        }
    } out{api.free};
    out.raw.text.capacity=15;
    out.built=BuildText(api,field,object,scope,&out.raw,index);
    if (!out.built || out.raw.text.size>4096) return {};
    auto text=engine::String(reinterpret_cast<Ptr>(&out.raw.text));
    if(text.size()!=out.raw.text.size || text.find('\0')!=std::string::npos)return {};
    return text;
}

J Text(const Calls& api,Field field,Ptr object,Ptr scope,Id index=MaxOptions) {
    auto raw=RawText(api,field,object,scope,index);
    if(!raw)return nullptr;
    auto& text=*raw;
    if(field==Field::Tooltip||field==Field::SiteTooltip){
        // Debug-mode tooltips append AI weights and scope traces. These can
        // include invisible FROM targets. Keep only the normal option hint.
        for(const auto tag:{"AI Weight:","Scopes:","ROOT:","THIS:","FROM:","FROMFROM:"}){
            auto pos=text.find(tag);
            if(pos!=text.npos)text.erase(pos);
        }
        while(!text.empty()&&(text.back()=='-'||static_cast<unsigned char>(text.back())<=32))text.pop_back();
        if(text.find_first_not_of(" \t\r\n-")==text.npos)return nullptr;
    }
    return text.empty() || text.find('\0')!=std::string::npos ? J(nullptr) : J(text);
}

bool Verify(const Calls& api,Ptr event,Ptr scope,bool primary,Id index,bool dialog=false) noexcept {
    Selection s{api,scope,primary};
    return index<MaxOptions && s.Open(event) && s.Visible(index)==Result::Yes &&
        s.Allowed(index)==(dialog?Result::Special:Result::Yes) && s.options.Stable();
}
J Page(const Calls& api,Ptr event,Ptr scope,bool primary,Id offset,Id limit,Conversation conversation={},bool site=false,
    bool spy=false,const std::function<bool(Id)>& nativeSelection={},bool rift=false) {
    Selection s{api,scope,primary,spy};
    if (!limit || limit>MaxOptions || !s.Open(event)) return nullptr;
    std::array<Id,MaxOptions> visible{};
    std::array<Result,MaxOptions> outcomes{};
    Id total=0,choices=0,dialogs=0;
    for (Id i=0;i<s.options.count;++i) {
        auto shown=s.Visible(i);
        if (shown==Result::Unknown) return nullptr;
        if (shown!=Result::Yes) continue;
        visible[total++]=i;
        outcomes[i]=s.Allowed(i,site||spy);
        if(outcomes[i]==Result::Unknown)return nullptr;
        // Count actual native choices before slicing the page. The number
        // of terminal options must not depend on the requested cursor.
        if(outcomes[i]==Result::Yes&&nativeSelection&&!nativeSelection(i))outcomes[i]=Result::Rejected;
        choices+=outcomes[i]==Result::Yes;
        dialogs+=outcomes[i]==Result::Special;
    }
    if (!s.options.Stable()) return nullptr;
    J rows=J::array();
    const bool pending=conversation.pending(choices,dialogs);
    // Preview text is not a cost receipt or a prediction of actual effects.
    // Only return text for visible entries within the requested page.
    for (Id n=offset;n<total && rows.size()<limit;++n) {
        const Id i=visible[n];
        auto result=outcomes[i];
        if (result==Result::Unknown) return nullptr;
        J reason=nullptr;
        const bool dialog=result==Result::Special;
        const bool available=dialog && conversation.canAsk && pending;
        if (dialog && !available) reason="dialog_requires_fresh_managed_choice";
        if (result==Result::No) reason="native_allow_failed";
        if (result==Result::Rejected) reason=rift?"native_rift_event_selection_rejected":spy?"native_spy_event_selection_rejected":"native_selection_rejected";
        rows.push_back({{"option_index",i},{"name",Text(api,Field::Name,s.options.entries[i],scope)},
            {"allowed",result==Result::Yes||available},{"blocked_reason",std::move(reason)},
            {"selection_kind",dialog?"dialog_only":"resolve"},
            {"closes_event",!dialog},
            {"cost",nullptr},{"condition_hint",nullptr}});
        if((primary&&api.preview)||((site||spy)&&api.sitePreview)){
            auto text=Text(api,(site||spy)?Field::SiteTooltip:Field::Tooltip,event,scope,i);
            if(!text.is_null())rows.back()[result==Result::No||result==Result::Rejected?
                "condition_hint":"native_tooltip"]=std::move(text);
        }
    }
    const auto next=offset+rows.size();
    J out={{"title",Text(api,Field::Title,event,scope)},{"description",Text(api,Field::Description,event,scope)},
        {"offset",offset},{"limit",limit},{"returned_count",rows.size()},{"total_count",total},
        {"terminal_choice_count",choices},{"dialog_count",dialogs},
        {"native_path",pending?"autonomous_choice":choices?"forced_or_unique":"native_after_or_dialog"},
        {"requires_resolution",pending},
        {"has_more",next<total},{"next_offset",next<total?J(next):J(nullptr)},{"options",std::move(rows)}};
    if (!s.options.Stable()) return nullptr;
    return out;
}
}

// 198464 registers response_text (2EBB). B2EC60..B2ECCA appends
// the localization key to option +150 via 173100, stride 0x30.
// +400 is a sound key. Do not expose other options or guess which
// alternative was shown if several response keys are present.
J DialogResponse(Ptr b,const event_source::Row& r){
    Id chosen{},count{};
    if(r.dialog==engine::InvalidId||!r.primary||
       Pointer(b+0x198464)!=0xba0235fc2d058d4cULL||Pointer(b+0x19846b)!=0x0d8d4800002ebbbaULL||
       Pointer(b+0xb2ec60)!=0x0f00002ebbf88141ULL||Pointer(b+0xb2ecbd)!=0x8d4800000164958bULL||
       Pointer(b+0xb2ecc3)!=0xe8000001508d8d48ULL||Pointer(b+0xb2ecca)!=0x834890ff644431e8ULL||
       Pointer(b+0x173149)!=0xe1f74800000030b8ULL||Pointer(b+0x173167)!=0x04e6c14876348d48ULL||
       !event_source::DialogSelected(r.open,r.event,chosen,[](Ptr at,auto& value){return Read(at,value);})||
       chosen!=r.dialog)return nullptr;
    const auto items=Pointer(r.event+0x628);
    const auto selected=items?Pointer(items+16*chosen):0;
    if(!selected||!Read(selected+0x164,count)||count>1024)return nullptr;
    if(count!=1)return {{"option_index",chosen},{"response_count",count},{"text",nullptr},
        {"reason",count?"response_alternative_unverified":"no_response_text"}};
    const auto list=Pointer(selected+0x158);
    if(!list)return nullptr;
    const auto key=engine::String(list+0x10);
    if(key.empty()||key.size()>512||key.find_first_of("\r\n\t")!=std::string::npos||key.find('\0')!=std::string::npos)
        return nullptr;
    const auto text=engine::Localize(b,key);
    Id after{};
    if(!Read(selected+0x164,after)||after!=count||list!=Pointer(selected+0x158))return nullptr;
    return {{"option_index",chosen},{"response_count",count},{"response_key",key},{"text",text.empty()?J(nullptr):J(text)},
        {"rendering","localized_key_only"}};
}
bool Profile(Ptr base) noexcept {
    if (!base || base>UINTPTR_MAX-0x11BC000) return false;
    for (const auto& sig:profile) if (Pointer(base+sig.rva)!=sig.bytes) return false;
    return true;
}
bool ChoiceAvailable(Ptr base,Ptr event,Ptr scope,Conversation conversation) noexcept {
    if(!Profile(base))return false;
    const auto api=Native(base);
    Selection s{api,scope,true};
    if(!s.Open(event)||(s.exclusive>=0&&!conversation.continuing))return false;
    unsigned choices=0,dialogs=0;
    for(Id i=0;i<s.options.count;++i){
        const auto shown=s.Visible(i);
        if(shown==Result::Unknown)return false;
        if(shown!=Result::Yes)continue;
        const auto value=s.Allowed(i);
        if(value==Result::Unknown)return false;
        choices+=value==Result::Yes;
        dialogs+=value==Result::Special;
        if(conversation.pending(choices,dialogs))return s.options.Stable();
    }
    return false;
}
bool Legal(Ptr base,Ptr event,Ptr scope,bool primary,Id index,bool dialog) noexcept {
    return Profile(base) && Verify(Native(base),event,scope,primary,index,dialog);
}
J Details(Ptr base,Ptr event,Ptr scope,bool primary,Id offset,Id limit,Conversation conversation) {
    if (!Profile(base)) return nullptr;
    auto api=Native(base);
    if(primary)api.preview=preview(base);
    return Page(api,event,scope,primary,offset,limit,conversation);
}
J Header(Ptr base,const event_source::Row& row) {
    if(!Profile(base)||!row.primary||!row.event||!row.scope)return nullptr;
    const auto api=Native(base);
    J result={{"title",Text(api,Field::Title,row.event,row.scope)},
        {"description",Text(api,Field::Description,row.event,row.scope)}};
    if(row.dialog!=UINT32_MAX)result["dialog_response"]=DialogResponse(base,row);
    return result;
}
J SiteDetails(Ptr base,Ptr event,Ptr scope,Id offset,Id limit) {
    if(!Profile(base))return nullptr;
    auto api=Native(base);
    if(Pointer(base+fn::CEventOption_GetDescForOptionAtIndex)==0x6c894808245c8948ULL)
        api.sitePreview=reinterpret_cast<Calls::SitePreview>(base+fn::CEventOption_GetDescForOptionAtIndex);
    return Page(api,event,scope,false,offset,limit,{},true);
}
bool SiteLegal(Ptr base,Ptr event,Ptr scope,Id index) noexcept {
    if(!Profile(base))return false;
    const auto api=Native(base);
    Selection panel{api,scope,false};
    return panel.Open(event)&&panel.Visible(index)==Result::Yes&&panel.Allowed(index,true)==Result::Yes&&panel.options.Stable();
}
std::optional<std::string> SiteArchiveText(Ptr base,Ptr event,Ptr scope,Id index) {
    if(!SiteLegal(base,event,scope,index)||Pointer(base+fn::CEventOption_GetDescForOptionAtIndex)!=0x6c894808245c8948ULL)return {};
    auto api=Native(base);
    api.sitePreview=reinterpret_cast<Calls::SitePreview>(base+fn::CEventOption_GetDescForOptionAtIndex);
    return RawText(api,Field::SiteTooltip,event,scope,index);
}
namespace {
bool SpyProfile(Ptr b)noexcept {
    return Profile(b)&&Pointer(b+0x1454242)==0x74c084ff6d9bf9e8ULL&&
        Pointer(b+0x145428a)==0xd0b60fff6da131e8ULL&&Pointer(b+0x1455c55)==0x6745c7ff6d6fe6e8ULL&&
        Pointer(b+0x1455f2e)==0x44894c30246c8844ULL&&Pointer(b+0x1455f4b)==0x8b4990ff6d6cf0e8ULL&&
        Pointer(b+fn::CEventOption_GetDescForOptionAtIndex)==0x6c894808245c8948ULL;
}
}
// 127D53B..127D593 uses potential(true,false) and then allow.
// 1280F26 includes conditions in the tooltip. 1281347 omits them in the archive.
bool RiftProfile(Ptr b)noexcept {
    return Profile(b)&&Pointer(b+0x127D54B)==0x74C084FF8B08F0E8ULL&&
        Pointer(b+0x127D593)==0xD0B60FFF8B0E28E8ULL&&Pointer(b+0x1280F26)==0x0085C7FF8ABD15E8ULL&&
        Pointer(b+0x1281347)==0x8D4890FF8AB8F4E8ULL&&
        Pointer(b+fn::CEventOption_GetDescForOptionAtIndex)==0x6c894808245c8948ULL;
}
namespace {
J ChapterDetails(Ptr b,Ptr event,Ptr scope,Id offset,Id limit,const std::function<bool(Id)>& nativeSelection,bool rift) {
    if(!(rift?RiftProfile(b):SpyProfile(b)))return nullptr;
    auto api=Native(b);
    api.sitePreview=reinterpret_cast<Calls::SitePreview>(b+fn::CEventOption_GetDescForOptionAtIndex);
    return Page(api,event,scope,true,offset,limit,{},false,true,nativeSelection,rift);
}
bool ChapterLegal(Ptr b,Ptr event,Ptr scope,Id index,bool rift)noexcept{
    if(!(rift?RiftProfile(b):SpyProfile(b)))return false;
    const auto api=Native(b);
    Selection panel{api,scope,true,true};
    return panel.Open(event)&&panel.Visible(index)==Result::Yes&&panel.Allowed(index,true)==Result::Yes&&panel.options.Stable();
}
std::optional<std::string> ChapterText(Ptr b,Ptr event,Ptr scope,Id index,bool rift) {
    if(!ChapterLegal(b,event,scope,index,rift))return {};
    auto api=Native(b);
    api.sitePreview=reinterpret_cast<Calls::SitePreview>(b+fn::CEventOption_GetDescForOptionAtIndex);
    return RawText(api,Field::SpyArchive,event,scope,index);
}
}
J SpyDetails(Ptr b,Ptr event,Ptr scope,Id offset,Id limit,const std::function<bool(Id)>& nativeSelection) {
    return ChapterDetails(b,event,scope,offset,limit,nativeSelection,false);
}
J RiftDetails(Ptr b,Ptr event,Ptr scope,Id offset,Id limit,const std::function<bool(Id)>& nativeSelection) {
    return ChapterDetails(b,event,scope,offset,limit,nativeSelection,true);
}
bool SpyLegal(Ptr b,Ptr event,Ptr scope,Id index)noexcept{return ChapterLegal(b,event,scope,index,false);}
bool RiftLegal(Ptr b,Ptr event,Ptr scope,Id index)noexcept{return ChapterLegal(b,event,scope,index,true);}
std::optional<std::string> SpyArchiveText(Ptr b,Ptr event,Ptr scope,Id index) {
    return ChapterText(b,event,scope,index,false);
}
std::optional<std::string> RiftArchiveText(Ptr b,Ptr event,Ptr scope,Id index) {
    return ChapterText(b,event,scope,index,true);
}
} // namespace ai_player::event_options

