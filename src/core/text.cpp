#include "text.h"
#include <charconv>
namespace px {
Text::Empty Text::blank{};
Text::~Text() {
    if (block != &blank.header) std::free(block);
}
Text decimal(long long v) {
    char buf[32];
    auto end = std::to_chars(buf, buf + sizeof(buf), v).ptr;
    return {buf, static_cast<size_t>(end - buf)};
}
Text::Text(const char* s) : Text(View(s)) {}
Text::Text(const char* p, size_t n) : Text(View(p, n)) {}
Text::Text(View s) {
    append(s);
}
Text::Text(size_t n, char c) {
    resize(n, c);
}
Text::Text(const Text& other) : Text(View(other)) {}
void Text::reserve(size_t n) {
    if (n <= block->capacity) return;
    constexpr size_t limit = PTRDIFF_MAX - sizeof(Block) - 1;
    if (n > limit) std::abort();
    size_t cap = std::max({n, block->capacity + std::min(block->capacity, limit - block->capacity), size_t{32}});
    size_t len = size();
    auto* b = static_cast<Block*>(std::realloc(block == &blank.header ? nullptr : block, sizeof(Block) + cap + 1));
    if (!b) std::abort();
    block = b;
    block->length = len;
    block->capacity = cap;
    storage()[len] = 0;
}
void Text::resize(size_t n, char c) {
    auto len = size();
    reserve(n);
    if (block == &blank.header) return;
    if (n > len) std::memset(storage() + len, c, n - len);
    storage()[n] = 0;
    block->length = n;
}
Text& Text::append(View s) {
    if (s.empty()) return *this;
    auto len = size();
    if (s.size() > SIZE_MAX - len) std::abort();
    // An appended slice can refer to this same allocation across realloc.
    auto offset = reinterpret_cast<uintptr_t>(s.data()) - reinterpret_cast<uintptr_t>(data());
    reserve(len + s.size());
    std::memmove(data() + len, offset <= len ? data() + offset : s.data(), s.size());
    block->length = len + s.size();
    data()[size()] = 0;
    return *this;
}
Text& Text::assign(View s) {
    Text t(s);
    *this = std::move(t);
    return *this;
}
void Text::push_back(char c) {
    auto len = size();
    resize(len + 1);
    data()[len] = c;
}
void Text::erase(size_t i, size_t n) {
    auto len = size();
    if (i > len) std::abort();
    auto count = std::min(len - i, n);
    if (count) {
        std::memmove(data() + i, data() + i + count, len - i - count);
        resize(len - count);
    }
}

Text& Text::append(const char* s) {
    return append(View(s));
}
Text& Text::operator+=(const char* s) {
    return append(s);
}
bool Text::operator==(const char* s) const {
    return compare(s) == 0;
}
Text operator+(Text a, const char* b) {
    a += b;
    return a;
}
Text operator+(Text a, std::string_view b) {
    a += b;
    return a;
}
Text operator+(const char* a, const Text& b) {
    Text result(a);
    result += b;
    return result;
}
Text operator+(Text a, char b) {
    a += b;
    return a;
}
} // namespace px