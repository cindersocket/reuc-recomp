#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

namespace gx {
// A std::unordered_map that finds the keys it was asked for lately without a hash table's division, which 32-bit ARM processors such as the PS Vita's do in software.
// Entries stay where they are until they are erased, so the front holds pointers to them.
template <class Key, class Value, unsigned Bits> class FrontMap {
public:
    using Map = std::unordered_map<Key, Value>;
    Value* find(Key key) {
        Slot& s = slots_[place(key)]; if (s.value && s.key == key) return s.value;
        const auto found = map_.find(key); if (found == map_.end()) return nullptr;
        s = {key, &found->second}; return s.value;
    }
    Value& operator[](Key key) {
        Slot& s = slots_[place(key)]; if (s.value && s.key == key) return *s.value;
        Value& value = map_[key]; s = {key, &value}; return value;
    }
    template <class Predicate> void erase_if(Predicate predicate) {   // predicate(key, value)
        for (auto i = map_.begin(); i != map_.end();) if (predicate(i->first, i->second)) { Slot& s = slots_[place(i->first)]; if (s.key == i->first) s = {}; i = map_.erase(i); } else ++i;
    }
    void clear() { map_.clear(); slots_.fill({}); }
    size_t size() const { return map_.size(); }
private:
    struct Slot { Key key{}; Value* value = nullptr; };
    static size_t place(Key key) { uint32_t k; if constexpr (sizeof(Key) > 4) { const uint64_t wide = uint64_t(key); k = uint32_t(wide ^ wide >> 32); } else k = uint32_t(key); return (k * 0x9E3779B1u) >> (32 - Bits); }
    Map map_; std::array<Slot, size_t(1) << Bits> slots_{};
};
}
