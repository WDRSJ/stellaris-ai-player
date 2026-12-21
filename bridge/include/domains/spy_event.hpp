#pragma once
#include "domains/spy_orders.hpp"
#include <set>
#include <vector>

namespace ai_player::spy_event {
using spy_orders::Ptr;
using spy_orders::Id;
using spy_orders::J;
struct PairedArchive {
    Ptr world{},networkObject{},operationObject{},eventRow{},open{},handle{},definition{};
    Id country{},network{},operation{},event{},definitionId{};
    std::string text;
    bool operator==(const PairedArchive&) const=default;
};
bool PairedChoiceProfile(Ptr image) noexcept;
bool PreparePairedArchive(Ptr image,Id country,const J& args,Ptr& command,J& canonical,PairedArchive& capture);
bool DecodePairedArchive(Ptr image,Id country,Ptr command,J& canonical,PairedArchive* capture=nullptr);
bool ConfirmPairedArchive(Ptr image,const PairedArchive& state,Id source,Id sequence,J& result);
void ResetPairedArchive() noexcept;
bool PreparePairedSelection(Ptr image,Id country,const J& args,Ptr& command,J& result);
bool PairedSelectionPayload(Ptr image,Id country,Ptr command,Id event,Id definition,Id option,
    Id source,Id& network,Id& operation,Id& archiveSequence) noexcept;
Ptr PairedSelectionEvent(Ptr image,Id country,Id event,Id definition,Id option,Id network,Id operation,
    Id source,Id archiveSequence) noexcept;
J Details(Ptr image,Id country,Id network,Id operation,Id event,Id offset,Id limit);
bool Unresolved(Ptr image,Id country,std::set<Id>& events);
void Pending(Ptr image,Id country,Id network,Id operation,Id history,Id event,bool archived,J& item);
class Watch {
    struct Selection {
        PairedArchive original;
        std::string archivedBy;
        std::uint64_t scope{};
        Id option{};
        bool confirmed{},attempted{};
    };
    std::vector<Selection> selections;
public:
    void Continuation(J& details,std::uint64_t orderScope)const;
    J ResolveChoice(Ptr image,Id country,std::uint64_t orderScope,const std::string& operationId,
        const J& parameters,const std::function<bool()>& live);
};
} // namespace ai_player::spy_event
