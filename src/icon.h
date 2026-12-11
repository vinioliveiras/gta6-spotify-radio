#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace icon
{
    extern const uint64_t Txd;
    extern const uint32_t Tex;
    bool Create(uint8_t* base, uint32_t stamp);   // on the title's init thread, once
    bool Ready();
    void Pump();                                   // on a title thread: writes a waiting picture
    void Set(std::vector<uint8_t> rgba);           // any thread: 256x256 RGBA (premultiplied)
    std::vector<uint8_t> Logo();
    bool Decode(const uint8_t* data, size_t n, std::vector<uint8_t>& out);   // COM initialised
}
