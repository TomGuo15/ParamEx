#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace px {
namespace storage {
using Relocate = void (*)(void*, void*, size_t);
struct Buffer {
    void* memory{};
    size_t used{}, capacity{};
    void* allocate(size_t need, size_t bytes);
    void replace(void* block, size_t bytes, Relocate relocate);
    using Construct = void (*)(void*, void*);
    void* append(size_t bytes, Relocate relocate, Construct construct, void* value);
};
} // namespace storage
// Contiguous storage. Allocation and growth are shared by all element types.
template <class T> class Vector : private storage::Buffer {

    static void relocate(void* dest, void* src, size_t n) {
        auto next = static_cast<T*>(dest), old = static_cast<T*>(src);
        for (size_t i = 0; i < n; ++i) {
            std::construct_at(next + i, std::move(old[i]));
            std::destroy_at(old + i);
        }
    }
    void adopt(void* block) {
        static_assert(alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
        if constexpr (std::is_trivially_copyable_v<T>)
            replace(block, sizeof(T), nullptr);
        else
            replace(block, sizeof(T), relocate);
    }
    static constexpr storage::Relocate mover() {
        static_assert(alignof(T) <= __STDCPP_DEFAULT_NEW_ALIGNMENT__);
        if constexpr (std::is_trivially_copyable_v<T>)
            return nullptr;
        else
            return relocate;
    }
    static void moveOne(void* target, void* value) {
        std::construct_at(static_cast<T*>(target), std::move(*static_cast<T*>(value)));
    }
    static void copyOne(void* target, void* value) {
        std::construct_at(static_cast<T*>(target), *static_cast<const T*>(value));
    }
    static void defaultOne(void* target, void*) { std::construct_at(static_cast<T*>(target)); }

public:
    using iterator = T*;
    using const_iterator = const T*;
    using value_type = T;
    using size_type = size_t;
    Vector() = default;
    explicit Vector(size_t n) { resize(n); }
    Vector(size_t n, const T& t) {
        reserve(n);
        while (used < n) emplace_back(t);
    }
    template <class I>
        requires(!std::is_integral_v<I>)
    Vector(I first, I last) {
        assign(first, last);
    }
    Vector(std::initializer_list<T> values) : Vector(values.begin(), values.end()) {}
    Vector(const Vector& v) : Vector(v.begin(), v.end()) {}
    Vector(Vector&& v) noexcept : storage::Buffer(std::exchange(static_cast<Buffer&>(v), {})) {}
    Vector& operator=(Vector&& v) noexcept {
        if (this != &v) {
            clear();
            ::operator delete(memory);
            static_cast<Buffer&>(*this) = std::exchange(static_cast<Buffer&>(v), {});
        }
        return *this;
    }
    Vector& operator=(const Vector& v) {
        if (this != &v) assign(v.begin(), v.end());
        return *this;
    }
    Vector& operator=(std::initializer_list<T> v) {
        assign(v.begin(), v.end());
        return *this;
    }
    ~Vector() {
        clear();
        ::operator delete(memory);
    }
    T* data() { return static_cast<T*>(memory); }
    const T* data() const { return static_cast<const T*>(memory); }
    T* begin() { return data(); }
    T* end() { return data() + used; }
    const T* begin() const { return data(); }
    const T* end() const { return data() + used; }
    auto rbegin() { return std::make_reverse_iterator(end()); }
    auto rend() { return std::make_reverse_iterator(begin()); }
    auto rbegin() const { return std::make_reverse_iterator(end()); }
    auto rend() const { return std::make_reverse_iterator(begin()); }
    bool empty() const { return !used; }
    T& at(size_t i) {
        if (i >= used) std::abort();
        return data()[i];
    }
    const T& at(size_t i) const {
        if (i >= used) std::abort();
        return data()[i];
    }
    size_t size() const { return used; }
    T& operator[](size_t i) { return data()[i]; }
    const T& operator[](size_t i) const { return data()[i]; }
    T& front() { return *data(); }
    const T& front() const { return *data(); }
    T& back() { return data()[used - 1]; }
    const T& back() const { return data()[used - 1]; }
    void clear() {
        std::destroy_n(data(), used);
        used = 0;
    }
    void reserve(size_t n) {
        if (n > capacity) adopt(allocate(n, sizeof(T)));
    }
    void resize(size_t n) {
        if (n < used) {
            std::destroy_n(data() + n, used - n);
            used = n;
        } else {
            reserve(n);
            std::uninitialized_value_construct_n(end(), n - used);
            used = n;
        }
    }
    T& emplace_back() { return *static_cast<T*>(append(sizeof(T), mover(), defaultOne, nullptr)); }
    T& emplace_back(const T& t) {
        return *static_cast<T*>(append(sizeof(T), mover(), copyOne, const_cast<T*>(&t)));
    }
    T& emplace_back(T&& t) { return *static_cast<T*>(append(sizeof(T), mover(), moveOne, &t)); }
    template <class... A> T& emplace_back(A&&... args) {
        T value(std::forward<A>(args)...);
        return emplace_back(std::move(value));
    }
    void push_back(const T& t) { emplace_back(t); }
    void push_back(T&& t) { emplace_back(std::move(t)); }
    void pop_back() { std::destroy_at(data() + --used); }
    template <class I> void assign(I first, I last) {
        clear();
        if constexpr (std::random_access_iterator<I>) reserve(static_cast<size_t>(last - first));
        for (; first != last; ++first) emplace_back(*first);
    }
    T* erase(T* first, T* last) {
        if (first == last) return first;
        auto tail = std::move(last, end(), first);
        std::destroy(tail, end());
        used = static_cast<size_t>(tail - begin());
        return first;
    }
    T* erase(T* it) { return erase(it, it + 1); }
    template <class... A> T* emplace(T* pos, A&&... args) {
        size_t i = static_cast<size_t>(pos - begin());
        if (i == used) return &emplace_back(std::forward<A>(args)...);
        T item(std::forward<A>(args)...);
        emplace_back(std::move(back()));
        std::move_backward(begin() + i, end() - 2, end() - 1);
        data()[i] = std::move(item);
        return begin() + i;
    }
    T* insert(T* pos, const T& t) { return emplace(pos, t); }
    T* insert(T* pos, T&& t) { return emplace(pos, std::move(t)); }
    template <class I> T* insert(T* pos, I first, I last) {
        size_t i = static_cast<size_t>(pos - begin()), at = i;
        for (; first != last; ++first) emplace(begin() + at++, *first);
        return begin() + i;
    }
    bool operator==(const Vector& v) const { return size() == v.size() && std::equal(begin(), end(), v.begin()); }
};
} // namespace px
