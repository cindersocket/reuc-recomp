#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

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
        for (auto i = map_.begin(); i != map_.end();) if (predicate(i->first, i->second)) { forget(i->first); i = map_.erase(i); } else ++i;
    }
    // Erases one entry if the predicate says so. True: there is no such entry any more.
    template <class Predicate> bool erase_one(Key key, Predicate predicate) {
        const auto found = map_.find(key); if (found == map_.end()) return true;
        if (!predicate(key, found->second)) return false;
        forget(key); map_.erase(found); return true;
    }
    // erase_if for one of `parts` parts of the entries. Every entry that stays has its turn once in `parts` calls with part = 0, 1, 2 and so on, unless the table grows meanwhile.
    template <class Predicate> void erase_part(size_t part, size_t parts, Predicate predicate) {
        const size_t buckets = map_.bucket_count(), end = buckets * (part + 1) / parts; std::vector<Key> gone;
        for (size_t b = buckets * part / parts; b < end; ++b) for (auto i = map_.begin(b); i != map_.end(b); ++i) if (predicate(i->first, i->second)) gone.push_back(i->first);
        for (const Key key : gone) { forget(key); map_.erase(key); }
    }
    void clear() { map_.clear(); slots_.fill({}); }
    size_t size() const { return map_.size(); }
private:
    struct Slot { Key key{}; Value* value = nullptr; };
    static size_t place(Key key) { uint32_t k; if constexpr (sizeof(Key) > 4) { const uint64_t wide = uint64_t(key); k = uint32_t(wide ^ wide >> 32); } else k = uint32_t(key); return (k * 0x9E3779B1u) >> (32 - Bits); }
    void forget(Key key) { Slot& s = slots_[place(key)]; if (s.key == key) s = {}; }
    Map map_; std::array<Slot, size_t(1) << Bits> slots_{};
};
}
