#include "vector.h"
namespace px::storage {
void* Buffer::allocate(size_t need, size_t bytes) {
    auto limit = static_cast<size_t>(PTRDIFF_MAX) / bytes;
    if (need > limit) std::abort();
    capacity = std::max(need, capacity + std::min(capacity, limit - capacity));
    return ::operator new(capacity * bytes);
}
void Buffer::replace(void* block, size_t bytes, Relocate relocate) {
    if (used) {
        if (relocate)
            relocate(block, memory, used);
        else
            std::memcpy(block, memory, used * bytes);
    }
    ::operator delete(memory);
    memory = block;
}
void* Buffer::append(size_t bytes, Relocate relocate, Construct construct, void* value) {
    void* block = used == capacity ? allocate(used + 1, bytes) : memory;
    void* tail = static_cast<char*>(block) + used * bytes;
    construct(tail, value);
    if (block != memory) replace(block, bytes, relocate);
    ++used;
    return tail;
}
} // namespace px::storage
