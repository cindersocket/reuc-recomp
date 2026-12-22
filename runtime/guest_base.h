#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace uc {
struct GuestBlock { uint32_t address, size; };
// Where guest RAM is in this process: guest address g is at `base + g`.
// Normal builds map the whole 4 GiB guest range (guest_mem_posix.cpp, guest_mem_win.cpp) and the base is a plain pointer.
// UC_COMPACT_MEMORY is for hosts without room for that (32-bit, the PS Vita): only the 88 MB of RAM and the locked cache exist, and `+` finds the block by the
// top four address bits. An address outside them gives a pointer into the first 256 MB of the host's address space, which is never mapped there, so it still faults.
// One `base + address` must stay inside one block, which every guest object does.
#ifdef UC_COMPACT_MEMORY
struct GuestBase {
    GuestBase() = default;
    GuestBase(std::nullptr_t) {}
    uintptr_t delta[16]{};   // host address minus guest address, by guest address bits 28-31
    __attribute__((always_inline)) uint8_t* operator+(uint32_t address) const { return reinterpret_cast<uint8_t*>(delta[address >> 28] + address); }
    uint8_t& operator[](uint32_t address) const { return *(*this + address); }
    explicit operator bool() const { return delta[8] != 0; }
    bool operator==(const GuestBase&) const = default;
};
#else
using GuestBase = uint8_t*;
#endif
// The other direction: the 0x00000000-based guest address of a host pointer into guest RAM, 0xFFFFFFFF when it points elsewhere.
inline uint32_t guest_offset(const GuestBase& base, const void* pointer) {
    const auto host = reinterpret_cast<uintptr_t>(pointer);
    for (const auto [address, size] : {GuestBlock{0x00000000u, 0x01800000u}, GuestBlock{0x10000000u, 0x04000000u}, GuestBlock{0x20000000u, 0x00010000u}}) {
        const auto offset = host - reinterpret_cast<uintptr_t>(base + address);
        if (offset < size) return address + uint32_t(offset);
    }
    return 0xFFFFFFFFu;
}
}
