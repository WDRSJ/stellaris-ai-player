#pragma once
#include "sdk/access.hpp"
#include "core/p0_action_profiles.hpp"
#include <functional>
#include <nlohmann/json.hpp>

namespace ai_player::empire_reforms {class Watch;}
namespace ai_player::m56::effects {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Json=nlohmann::json;
#ifdef M56_PRODUCTION
bool ownEntry(Ptr image,Ptr rva,Ptr before) noexcept;
#endif
inline bool entry(Ptr image,Ptr rva,Ptr before) noexcept {
    if(engine::Pointer(image+rva)==before)return true;
#ifdef M56_PRODUCTION
    return ownEntry(image,rva,before);
#else
    return false;
#endif
}
Json agenda(Ptr image,Id country,bool single=false);
Json resolutionPage(Ptr image,Id country,const Json& params,bool single=false);
Json edictPage(Ptr image,Id country,const Json& params);
Json budgetPage(Ptr image,Id country,const Json& params);
Json marketPage(Ptr image,Id country,const Json& params);
Json rightsPage(Ptr image,Id country,const Json& params);
Json colonyPage(Ptr image,Id country,const Json& params);
void yardQueueChecks(Ptr image,Id country,bool reinforcement,Json& page);
void decisionEvents(Id c,std::string_view player,std::string_view date,Json& events);
void decisionControl(Id c,std::string_view player,std::string_view op,const Json& request,Json& data);
void stopCancelledQueue(const Json& proof) noexcept;
bool queueAlreadyDelivered(const Json& proof) noexcept;
#ifdef M56_PRODUCTION
Json templateQueueLinks(const Json& receipt,const Json& nativeEffect) noexcept;
void retireTemplateQueues(const Json& receipt) noexcept;
#endif
void marketSession(std::string_view session);
Json appointmentChoice(Ptr image,Id country,const Json& args,bool pairedRead);
void civicChoices(Ptr image,Id country,std::string_view method,Json& data,bool pairedRead=false);
Json singleAction(Ptr image,Id country,const Json& params,const std::function<bool()>& live,
                  std::uint64_t scope=0,std::string_view operation={},empire_reforms::Watch* species_watch=nullptr);
bool installAnomalyReadback(Ptr image) noexcept;
void disableAnomalyReadback() noexcept;
void anomalyEvents(Id country,std::uint64_t scope,std::string_view date,Json& events);
void anomalyChecks(Ptr image,Id country,Id fleet,Json& page,bool paired);
bool handles(std::string_view method,const Json& p);
missions::ActionProfiles actionProfiles() noexcept;
bool siteChoiceReady(Ptr image) noexcept;
unsigned switchRole(bool host) noexcept;
unsigned install(Ptr base,bool host);
const char* prepare(Ptr image,Id country,Id source,const std::string& id,const std::string& method,
                    const Json& p,Ptr& command,Json& out);
bool expectsYard(Ptr command) noexcept;
std::function<void()> beginStation(Ptr command) noexcept;
bool yardResult(const Json& e,const Json& charge);
void bindYard(Ptr image) noexcept;
void posted(bool ok) noexcept;
void observe(Ptr cmd,unsigned stage) noexcept;
void collect(Json& rows);
void receiveFollow(const Json& rows) noexcept;
void retire(const std::string& operation);
}
// Paired factories only detach freshly prepared, validated commands.
// No paired call may run the single-player executor or edit a live object.
namespace ai_player {
namespace special_native {
bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::uint32_t,std::string_view,std::uint32_t,std::uintptr_t&,nlohmann::json&,bool,bool);
std::uint32_t Direction(std::uintptr_t,std::uint32_t,std::uintptr_t);
}
namespace diplomatic_action { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::string_view,std::uint32_t,std::uintptr_t&); }
namespace diplomatic_inbox { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::string_view,bool,std::uintptr_t&); }
namespace war_actions { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::string_view,std::string_view,std::uint32_t,std::string_view,std::uintptr_t&,const nlohmann::json&); }
namespace claims { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,bool,std::uintptr_t&); }
namespace military { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::string_view,std::uint32_t,std::uintptr_t&); }
namespace embark { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uintptr_t&); }
namespace invasion { bool PreparePaired(std::uintptr_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,bool,std::uintptr_t&,bool,bool); }
}
