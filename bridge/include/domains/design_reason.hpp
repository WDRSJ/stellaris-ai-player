#pragma once
#include "sdk/semantics.hpp"

// IsValid's optional CString is owned by the game allocator. Keep the
// initialized text local to this check and copy it before CString::Free.
namespace ai_player::design_reason {
class NativeText {
    std::uintptr_t base;
    engine::detail::CString reason{};
public:
    explicit NativeText(std::uintptr_t image) noexcept : base(image){
        reason.text.capacity=15;
    }
    NativeText(const NativeText&)=delete;
    NativeText& operator=(const NativeText&)=delete;
    ~NativeText(){
        if(reason.text.capacity>15&&reason.text.heap_text>0x10000)
            engine::detail::FreeName(base+sdk::fn::CString_Free,&reason);
    }
    engine::detail::CString* output() noexcept {
        return engine::semantic_detail::Profile(base)?&reason:nullptr;
    }
    void report(nlohmann::json& row) const {
        auto text=engine::String(reinterpret_cast<std::uintptr_t>(&reason.text));
        if(!text.empty())row["native_explanation"]=std::move(text);
    }
};
}
