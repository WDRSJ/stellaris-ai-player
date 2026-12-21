#pragma once
#include "sdk/semantics.hpp"
#include "domains/colonization.hpp"

namespace ai_player::choice_message {
// The 4.6.2 survey and tradition validators append player-facing text to an
// optional initialized CString. Keep the null-buffer verdict authoritative.
struct Buffer {
    std::uintptr_t image;
    engine::detail::CString data{};
    explicit Buffer(std::uintptr_t b):image(b){ data.text.capacity=15; }
    Buffer(const Buffer&)=delete;
    Buffer& operator=(const Buffer&)=delete;
    ~Buffer(){
        if(data.text.capacity>=16 && data.text.heap_text>0x10000)
            engine::detail::FreeName(image+sdk::fn::CString_Free,&data);
    }
    std::string text() const {
        return colonization::CleanExplanation(engine::String(reinterpret_cast<std::uintptr_t>(&data.text)));
    }
};
}
