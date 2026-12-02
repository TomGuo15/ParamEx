#pragma once
#include <algorithm>
#include <utility>
#include "core/vector.h"

namespace px {
// Sorted entries keep workbook parts, instrument metadata and bias groups
// deterministic without allocating a tree node for each key.
template <class Key, class Value> class FlatMap {
    using Entry = std::pair<Key, Value>;
    Vector<Entry> entries;
    size_t position(const Key& key) const {
        auto it = std::lower_bound(entries.begin(), entries.end(), key,
                                   [](const Entry& e, const Key& k) { return e.first < k; });
        return static_cast<size_t>(it - entries.begin());
    }

public:
    auto begin() { return entries.begin(); }
    auto end() { return entries.end(); }
    auto begin() const { return entries.begin(); }
    auto end() const { return entries.end(); }
    bool empty() const { return entries.empty(); }
    void clear() { entries.clear(); }
    size_t size() const { return entries.size(); }
    auto find(const Key& key) const {
        auto i = position(key);
        return i < size() && entries[i].first == key ? begin() + i : end();
    }
    auto find(const Key& key) {
        auto i = position(key);
        return i < size() && entries[i].first == key ? begin() + i : end();
    }
    void erase(const Key& key) {
        auto it = find(key);
        if (it != end()) entries.erase(it);
    }
    bool contains(const Key& key) const { return find(key) != end(); }
    Value& operator[](const Key& key) {
        auto i = position(key);
        if (i == size() || entries[i].first != key) entries.emplace(begin() + i, key, Value{});
        return entries[i].second;
    }
    auto emplace(Key key, Value value) {
        auto i = position(key);
        if (i < size() && entries[i].first == key) return std::pair{begin() + i, false};
        return std::pair{entries.emplace(begin() + i, std::move(key), std::move(value)), true};
    }
    bool operator==(const FlatMap&) const = default;
};
} // namespace px
