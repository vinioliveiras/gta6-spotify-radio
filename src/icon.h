#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace icon
{
    extern const uint64_t VaultKey;               // the donor icon (a station not on the wheel)
    bool Start(uint8_t* base, uint32_t stamp);    // once the title is found
    bool Ready();
    void Keep();                                  // a few times a second, on our watch thread
    void Set(std::vector<uint8_t> rgba, bool logo);   // any thread: 256x256 RGBA (premultiplied), or the logo
    std::vector<uint8_t> Logo();
    bool Decode(const uint8_t* data, size_t n, std::vector<uint8_t>& out);   // COM initialised
}
