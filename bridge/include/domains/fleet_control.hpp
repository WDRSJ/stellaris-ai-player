#pragma once
#include "context/player_context.hpp"
#include "core/order_metrics.hpp"
#include "domains/space.hpp"
#include "domains/fleet_native.hpp"
#include "domains/move_receipt.hpp"
#include "domains/survey_receipt.hpp"
#include "domains/special_receipt.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/colonization.hpp"
#include <deque>
#include <map>
#include <set>
#include <vector>

namespace ai_player::fleets {

bool InstallSurveyReadback(std::uintptr_t base) noexcept;
void DisableSurveyReadback() noexcept;
void ResetSurveyReadback();

struct Answer {
    std::string status;
    Json data = Json::object();
};
struct AdditionalDomains {
    bool recruitment{}, transport{}, combat{}, events{};
    bool Any() const noexcept { return recruitment || transport || combat || events; }
};

// Mutable orders are owned exclusively by the game's window thread. Workers see
// only an immutable, scoped list of full IDs through Locked().
class Control {
public:
    void Sync(std::uintptr_t base, const PlayerManager& players);
    void Invalidate() noexcept;
    bool Locked(std::uint32_t country, std::uint32_t fleet) const noexcept;
    void Clear(std::uint32_t country);
    Answer Dispatch(std::uint32_t country, bool survey, const Json& params, bool build_outpost = false, bool colonize = false, bool special = false);
    Answer Build(std::uint32_t country, const Json& params, bool military = false,
                 const std::string& operation={},std::uint64_t scope=0);
    void CancelBuild(std::uint32_t country,std::uint64_t scope,std::uint32_t item,
                     const std::string& cancellation,Json& result);
    bool CoverIdle(std::uint32_t country, const Json& event);
    bool Guard(std::uint32_t country, std::uint32_t object, fleet_native::AiAction action,
               bool record_block = false) const noexcept;
    Answer Manage(std::uint32_t country, const Json& params);
    bool Domains(std::uint32_t country, bool exploration, bool expansion, bool reset = false, bool release = false,
                 bool colonize = false, bool build = false, bool release_colonization = false, bool special = false, bool military = false, bool shipbuilding = false, bool diplomacy = false,
                 AdditionalDomains domains = {});
    void PendingOffers(std::uint32_t country, std::set<std::uint32_t> serials);
    Json Policy(std::uint32_t country) const;
    void Reconcile();
    Json Drain(std::uint32_t country);
    Json DrainReceipts(std::uint32_t country);
    void Describe(std::uint32_t country, Json& page) const;
    std::uint64_t Revision(std::uint32_t country) const;
private:
    using Id = std::uint32_t;
    using Ptr = std::uintptr_t;
    struct Scope {
        Ptr base{}, state{}, idler{};
        std::uint64_t generation{}, lifecycle{};
        const PlayerManager* owner{};
        Id hours{};
        bool Live() const noexcept;
    };
    struct Order {
        std::uint64_t id{};
        Id country{}, fleet{}, ship{}, target{};
        bool survey{}, append{}, replace{}, full{}, confirmed{}, started{},survey_continuation{};
        bool seen_at_target{}, deferred{};
        bool objective_achieved{};
        bool build_outpost{}, scan_work_observed{}, colonize{}, landed{}, read_only{}, landing_work{}, idle_covered{};
        Id planet{UINT32_MAX}, species{UINT32_MAX}, colony{UINT32_MAX}, actual_species{UINT32_MAX}, construction_target{UINT32_MAX};
        Id landing_order{UINT32_MAX}, observed_other_colony{UINT32_MAX};
        colonization::landing::Watch landing_watch;
        bool landing_identity_conflict{}, landing_species_observed{}, colonizing_observed{};
        std::optional<double> progress;
        Id starbase{UINT32_MAX}, scan_id{UINT32_MAX};
        Id active_scan{UINT32_MAX}, holder_kind{UINT32_MAX}, holder_id{UINT32_MAX};
        std::optional<bool> scan_orbit_ready;
        std::optional<std::int64_t> work, required;
        Json quote = Json::object();
        std::string identity_evidence, mega;
        special_receipt::Watch special_receipt;
        fleet_move::Watch move_watch;
        fleet_move::Point point;
        Id toward{UINT32_MAX}, entity{UINT32_MAX};
        const char* Action() const { return !mega.empty() ? "build_special_expansion" : colonize ? "colonize" : build_outpost ? "build_outpost" : survey ? "survey" : "move"; }
        Id surveyed_planets{}, total_planets{}, surveyed_holders{}, total_holders{};
        std::string status, reason, accepted, date;
        std::vector<Id> native_ids;
        std::vector<Id> preceding_ids;
        std::optional<Id> retargetable_move;
        std::optional<Id> next_move_id;
        std::optional<Id> baseline;
        std::optional<Id> baseline_total;
        std::set<survey_receipt::Holder> surveyed_by_order,survey_targets;
        survey_receipt::Watch survey_watch;
        void SurveyBaseline(const space::SystemSnapshot&);
        bool OwnsScan(const space::OrderSnapshot& item) const {
            return item.survey&&item.target_system_id==target&&survey_targets.contains({item.holder_kind,item.holder_id});
        }
        std::optional<Id> empty_since;
        struct Observation {
            Id system, order, token, queue_size, surveyed, total;
            std::int64_t x, y, work;
            bool operator==(const Observation&) const = default;
        };
        std::optional<Observation> stationary;
        Id stationary_since{}, sampled_at{};
        bool travelling{}, stalled{};
        order_metrics::Stamp metrics;
        bool Has(Id native) const;
        bool SpecialCompleted(const Json& proof) const;
        Json Receipt() const;
    };
    struct Track {
        std::deque<Order> queue;
        std::vector<Id> members;
        bool civilian{};
    };
    struct Assignment {
        Id ship{UINT32_MAX};
        bool science{}, constructor{}, managed{}, explicit_choice{}, colonizer{};
        std::vector<Id> members;
    };
    // The hook can run on an AI worker. Record only the first evidence of an
    // attempted lifecycle operation per protected fleet, action and tenure.
    struct Evidence {
        std::atomic<unsigned> seen{};
        unsigned published{}; // window thread only
    };
    struct ShipBuild {
        colonizer_build::Order engine;
        std::string token,operation;
        std::uint64_t scope{};
        Id missingSince{UINT32_MAX};
        Json receipt = Json::object();
        order_metrics::Stamp metrics;
    };
    struct BuildToken {
        std::uint64_t order;
        Id yard, design, species;
        std::uint8_t ordinaryClass{};
        bool interrupted{},cancelled{},unresolved{};
    };
    struct Empire {
        Ptr country{};
        std::uint64_t revision{};
        std::map<Id, Track> fleets;
        bool exploration{}, expansion{}, special{}, military{}, shipbuilding{}, diplomacy{}, colonization_hold{}, build_hold{};
        AdditionalDomains domains{};
        std::set<Id> offers;
        std::map<Id, Track> planets;
        // Detached receipts have no task locks and never re-enter Step/Submit.
        std::map<std::uint64_t, Track> passive_special, passive_fleet;
        std::map<std::uint64_t, ShipBuild> builds;
        std::map<std::string, BuildToken> build_tokens;
        std::set<Id> delivered_ships;
        std::map<Id,Id> initial_idle;
        struct Landing {Id ship, planet, hours;};
        std::map<Id,Landing> consumed;
        bool science_allowed{true}, outpost_allowed{true}, colony_allowed{true};
        Id last_rules_check{UINT32_MAX};
        std::map<Id, Assignment> assignments;
        std::map<Id, std::shared_ptr<Evidence>> evidence;
        std::deque<Json> events, terminal, receipts;
    };
    struct Protection {
        Scope scope;
        std::map<std::pair<Id, Id>, Ptr> ids;
        std::map<Id, Ptr> build, special, military, shipbuilding, diplomacy;
        std::map<Id, Ptr> recruitment, transport;
        std::map<Id,std::set<Id>> offers;
        struct Rule { Ptr owner; bool science{}, constructor{}, colonizer{}; std::shared_ptr<Evidence> evidence; };
        std::map<std::pair<Id, Id>, Rule> civilian;
        std::map<std::pair<Id, Id>, Rule> ships;
    };
    Scope scope_;
    std::map<Id, Empire> countries_;
    std::string date_;
    std::uint64_t sequence_{};
    std::atomic<std::shared_ptr<const Protection>> protection_;
    void Publish();
    void ReleaseLocal(Empire& empire);
    bool DetachSpecial(Empire& empire, Order& order);
    Answer CancelSpecial(Id country,Id fleet,Id native);
    Answer CancelMove(Id country,Id fleet,Id native);
    bool DetachTransit(Empire&,Order&);
    void ObserveTransit(Empire&);
    void ReadSurveyWrites(const Empire&,Order&) const;
    static bool SurveyCompletedByOrder(const Order&);
    void ObserveSpecial(Empire& empire);
    bool RefreshManaged(Id country, Empire& empire);
    fleet_native::Result Submit(Order& order);
    bool FinishStation(Empire& empire,Track& track);
    bool OutpostDone(Empire& empire, Track& track, const space::SystemSnapshot& system);
    void Settle(Empire& empire, Track& track, const colonization::PlanetState& planet);
    static void ObserveLandingOrder(Order& order,const space::FleetSnapshot& fleet);
    void BindLanding(Order& order);
    static bool ObserveLandingResult(Order& order);
    bool ColonyEnded(Order& order, const space::FleetSnapshot& fleet, const colonization::PlanetState& planet);
    bool CheckProgress(Empire& empire, Order& order, const space::FleetSnapshot& fleet,
                       const space::SystemSnapshot& target);
    void CancelReleased(Empire& empire,Id fleet);
    void ReconcileBuilds(Empire& empire);
    void Step(Empire& empire, Track& track);
    void Finish(Empire& empire, Track& track, std::string_view status, std::string_view reason = {});
    bool ValidCountry(Id id, Ptr country) const noexcept;
    static const Order* Current(const space::FleetSnapshot& fleet, const Track& track);
    static Json Summary(const space::FleetSnapshot& fleet, const Order* active);
};
} // namespace ai_player::fleets
