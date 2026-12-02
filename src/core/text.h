#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

namespace px {
// Owned UTF-8 text or binary bytes. Empty strings share their terminator.
class Text {
    using View = std::string_view;
    struct Block {
        size_t length, capacity;
    };
    struct Empty {
        Block header;
        char terminator;
    };
    static Empty blank;
    Block* block = &blank.header;

    char* storage() const noexcept { return reinterpret_cast<char*>(block + 1); }

public:
    static constexpr size_t npos = View::npos;
    Text() noexcept = default;
    Text(const char* s);
    Text(const char* p, size_t n);
    explicit Text(View s);
    Text(const std::string& s) : Text(View(s)) {}
    Text(size_t n, char c);
    Text(const Text& other);
    Text(Text&& other) noexcept : block(std::exchange(other.block, &blank.header)) {}
    ~Text();
    Text& operator=(Text other) noexcept {
        std::swap(block, other.block);
        return *this;
    }
    Text& operator=(const std::string& s) { return assign(s); }
    Text& operator=(View s) { return assign(s); }
    Text& operator=(const char* s) { return assign(s); }
    char* data() { return storage(); }
    const char* data() const { return storage(); }
    const char* c_str() const { return storage(); }
    size_t size() const { return block->length; }
    bool empty() const { return size() == 0; }
    operator View() const noexcept { return {data(), size()}; }
    auto begin() { return data(); }
    auto end() { return data() + size(); }
    auto begin() const { return data(); }
    auto end() const { return data() + size(); }
    char& operator[](size_t i) { return data()[i]; }
    char operator[](size_t i) const { return data()[i]; }
    char front() const { return data()[0]; }
    char back() const { return data()[size() - 1]; }
    void reserve(size_t n);
    void resize(size_t n, char c = 0);
    void clear() { resize(0); }
    void pop_back() { resize(size() - 1); }
    Text& assign(View s);
    Text& append(View s);
    Text& append(const char* s);
    Text& operator+=(const char* s);
    void push_back(char c);
    Text& operator+=(View s) { return append(s); }
    Text& operator+=(char c) {
        push_back(c);
        return *this;
    }
    int compare(View s) const { return View(*this).compare(s); }
    bool operator==(const Text& s) const { return !compare(s); }
    bool operator==(const char* s) const;
    auto operator<=>(const Text& s) const { return compare(s) <=> 0; }
    Text substr(size_t i, size_t n = npos) const { return Text(View(*this).substr(i, n)); }
    void erase(size_t i, size_t n = npos);
    size_t find(View s, size_t i = 0) const { return View(*this).find(s, i); }
    size_t find(char c, size_t i = 0) const { return View(*this).find(c, i); }
    size_t rfind(char c, size_t i = npos) const { return View(*this).rfind(c, i); }
    size_t rfind(View s, size_t i = npos) const { return View(*this).rfind(s, i); }
    size_t find_last_of(View s, size_t i = npos) const { return View(*this).find_last_of(s, i); }
    size_t find_first_of(View s, size_t i = 0) const { return View(*this).find_first_of(s, i); }
    size_t find_first_not_of(View s, size_t i = 0) const { return View(*this).find_first_not_of(s, i); }
    size_t find_last_not_of(View s, size_t i = npos) const { return View(*this).find_last_not_of(s, i); }
    bool starts_with(View s) const { return View(*this).starts_with(s); }
    bool starts_with(char s) const { return View(*this).starts_with(s); }
    bool ends_with(View s) const { return View(*this).ends_with(s); }
    bool ends_with(char s) const { return View(*this).ends_with(s); }
};
Text decimal(long long value);
Text operator+(Text a, const char* b);
Text operator+(Text a, std::string_view b);
Text operator+(const char* a, const Text& b);
Text operator+(Text a, char b);
} // namespace px