#pragma once
#include "core/operations.hpp"
#include "core/peer_compatibility.hpp"
#include "sdk/access.hpp"
#include <array>
#include <algorithm>

namespace ai_player::m56::session {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
struct Frame {
    bool host{},valid{};
    Id local{};
    std::uint64_t epoch{};
    std::array<Id,2> members{};
    bool identified() const noexcept {
        return valid&&epoch&&members[0]<members[1]&&members[1]!=engine::InvalidId&&
            (local==members[0]||local==members[1]);
    }
    bool operator==(const Frame&) const=default;
};
// No engine reference escapes this sample. The five identity values are used
// exclusively for equality on the simulation thread, never for a later read.
struct Identity {
    Ptr session{},transport{},state{},idler{},roster{};
    Frame frame;
    bool operator==(const Identity&) const=default;
};
std::optional<Identity> inspect(Ptr image,Ptr native) noexcept;
class Generation {
    std::optional<Identity> last;
    std::uint64_t id{};
public:
    bool peerSource(Ptr transport,Id key) const noexcept {
        return last&&id&&last->frame.valid&&!last->frame.host&&transport&&
            last->transport==transport&&key!=engine::InvalidId&&last->frame.local==key;
    }
    Frame observe(std::optional<Identity> now) {
        if(now!=last){last=now;++id;}
        Frame f=now?now->frame:Frame{};
        f.epoch=id;
        return f;
    }
};
bool install(bool observerReady=true) noexcept;
void remove() noexcept;
void revoke() noexcept;
Frame current() noexcept;
// A local CSession observation does not imply a playable world or a paired grant.
J localObservation();
// Only matches the transport and machine from the latest checked Peer
// callback. No engine pointers are dereferenced or leaked to the writer.
bool peerSource(Ptr transport,Id key) noexcept;
std::optional<Id> resolve(Ptr image,const Frame&,const std::string& session) noexcept;
J report();
J readiness(const Frame& frame,Id country,std::string_view method,bool paired);
bool canRead(const Frame& frame,Id country,std::string_view method,bool paired);
bool profile(Ptr image) noexcept;
bool dispatchSupported(Ptr image) noexcept;
}
