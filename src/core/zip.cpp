#include "zip.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace px {
namespace {
using Byte = unsigned char;
using U32 = std::uint32_t;

U32 word(std::string_view s, size_t p, unsigned width) {
    U32 v = 0;
    for (unsigned i = 0; i < width; ++i) v |= U32(Byte(s[p + i])) << (8 * i);
    return v;
}
void put(Text& s, size_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) s.push_back(char((value >> (8 * i)) & 255));
}
U32 crc32(std::string_view s) {
    static constexpr auto table = [] {
        std::array<U32, 256> t{};
        for (U32 i = 0; i < 256; ++i) {
            U32 v = i;
            for (int j = 0; j < 8; ++j) v = (v >> 1) ^ ((0u - (v & 1u)) & 0xedb88320u);
            t[i] = v;
        }
        return t;
    }();
    U32 v = ~0u;
    for (Byte c : s) v = (v >> 8) ^ table[(v ^ c) & 255];
    return ~v;
}
struct Bits {
    std::string_view src;
    size_t pos = 0;
    U32 value = 0;
    unsigned ready = 0;
    bool valid = true;
    unsigned take(unsigned n) {
        while (ready < n) {
            if (pos == src.size()) { valid = false; return 0; }
            value |= U32(Byte(src[pos++])) << ready;
            ready += 8;
        }
        const unsigned result = value & ((1u << n) - 1);
        ready -= n;
        value >>= n;
        return result;
    }
};

// RFC 1951 canonical codes, sorted by length then by symbol number.
struct Tree {
    std::array<unsigned, 16> counts{};
    std::array<unsigned, 288> symbols{};
    bool build(std::span<const Byte> lengths) {
        for (unsigned n : lengths) {
            if (n > 15) return false;
            if (n) ++counts[n];
        }
        std::array<unsigned, 16> offsets{};
        int slots = 1;
        for (unsigned n = 1; n <= 15; ++n) {
            slots = slots * 2 - int(counts[n]);
            if (slots < 0) return false;
            offsets[n] = offsets[n - 1] + counts[n - 1];
        }
        for (unsigned i = 0; i < lengths.size(); ++i)
            if (lengths[i]) symbols[offsets[lengths[i]]++] = i;
        return true;
    }
    unsigned read(Bits& bits) const {
        unsigned code = 0, start = 0, index = 0;
        for (unsigned n = 1; n <= 15; ++n) {
            code = (code << 1) | bits.take(1);
            if (code - start < counts[n]) return symbols[index + code - start];
            index += counts[n];
            start = (start + counts[n]) << 1;
        }
        bits.valid = false;
        return 0;
    }
};

bool inflate(std::string_view compressed, size_t expected, Text& out) {
    Bits b{compressed};
    out.reserve(std::min<size_t>(expected,65536));
    unsigned last;
    do {
        last = b.take(1);
        const unsigned kind = b.take(2);
        if (!b.valid) return false;
        if (kind == 0) {
            b.take(b.ready);
            const unsigned len = b.take(16);
            if ((len ^ b.take(16)) != 65535 || len > expected - out.size() ||
                len > compressed.size() - b.pos || !b.valid) return false;
            out.append(compressed.substr(b.pos, len));
            b.pos += len;
            continue;
        }
        // RFC 1951 limits the two alphabets to 288 and 32 symbols.
        Byte lengths[288+32];
        unsigned nl = 288, nd = 32;
        if (kind == 1) {
            std::fill_n(lengths,144,Byte{8});
            std::fill_n(lengths+144,112,Byte{9});
            std::fill_n(lengths+256,24,Byte{7});
            std::fill_n(lengths+280,8,Byte{8});
            std::fill_n(lengths+288,32,Byte{5});
        } else if (kind == 2) {
            nl = b.take(5) + 257;
            nd = b.take(5) + 1;
            const unsigned nc = b.take(4) + 4;
            if (nl > 286) return false;
            constexpr unsigned order[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            Byte sizes[19]{};
            for (unsigned i = 0; i < nc; ++i) sizes[order[i]] = static_cast<Byte>(b.take(3));
            Tree codes;
            if (!b.valid || !codes.build(sizes)) return false;
            unsigned used = 0;
            while (used < nl + nd) {
                unsigned c = codes.read(b), n = 1;
                if (!b.valid) return false;
                if (c == 16) {
                    if (!used) return false;
                    n = b.take(2) + 3;
                    c = lengths[used-1];
                } else if (c >= 17) {
                    n = c == 17 ? b.take(3) + 3 : b.take(7) + 11;
                    c = 0;
                }
                if (!b.valid || n > nl + nd - used) return false;
                std::fill_n(lengths+used,n,static_cast<Byte>(c));
                used += n;
            }
            if (!lengths[256]) return false;
        } else return false;
        Tree literals, distances;
        if (!literals.build({lengths,nl}) || !distances.build({lengths+nl,nd})) return false;
        for (;;) {
            const unsigned sym = literals.read(b);
            if (!b.valid) return false;
            if (sym < 256) {
                if (out.size() == expected) return false;
                out.push_back(char(sym));
            } else if (sym == 256) break;
            else {
                if (sym > 285) return false;
                unsigned len = sym - 254;
                if (sym == 285) len = 258;
                else if (sym >= 265) {
                    const unsigned extra = (sym - 261) / 4;
                    len = 3 + ((4 + ((sym - 265) % 4)) << extra) + b.take(extra);
                }
                const unsigned d = distances.read(b);
                if (d >= 30) return false;
                const unsigned extra = d < 4 ? 0 : d / 2 - 1;
                const unsigned back = d < 4 ? d + 1 : 1 + ((2 + (d & 1)) << extra) + b.take(extra);
                if (!b.valid || back > out.size() || len > expected - out.size()) return false;
                while (len--) out.push_back(out[out.size() - back]);
            }
        }
    } while (!last);
    return out.size() == expected && b.pos == compressed.size();
}
}

ZipFiles readZip(std::string_view s, Text& error) {
    error.clear();
    auto invalid = [&]() -> ZipFiles { error = "Invalid or unsupported ZIP/DEFLATE data"; return {}; };
    if (s.size() < 22) return invalid();
    size_t end = s.size() - 22;
    while (word(s,end,4) != 0x06054b50 || end + 22 + word(s,end+20,2) != s.size()) {
        if (end == 0 || s.size() - end > 65557) return invalid();
        --end;
    }
    const unsigned count = word(s,end+10,2);
    if (word(s,end+4,4) || word(s,end+8,2) != count) return invalid();
    size_t p = word(s,end+16,4);
    if (p > end || word(s,end+12,4) != end-p) return invalid();
    const size_t directory = p;
    ZipFiles files;
    size_t total = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (end-p < 46 || word(s,p,4) != 0x02014b50 || word(s,p+34,2)) return invalid();
        const U32 flags = word(s,p+8,2), method = word(s,p+10,2), crc = word(s,p+16,4);
        const size_t compressed = word(s,p+20,4), size = word(s,p+24,4), nameLen = word(s,p+28,2);
        const size_t local = word(s,p+42,4);
        if (nameLen > end-p-46) return invalid();
        const Text name(s.substr(p+46,nameLen));
        p += 46 + nameLen + word(s,p+30,2) + word(s,p+32,2);
        if (p > end || flags & ~0x080eu || (method != 0 && method != 8) || (local > directory || directory-local < 30) ||
            word(s,local,4) != 0x04034b50 || word(s,local+8,2) != method || word(s,local+6,2) != flags ||
            word(s,local+26,2) != nameLen || s.substr(local+30,nameLen) != name) return invalid();
        const size_t data = local + 30 + nameLen + word(s,local+28,2);
        if (data > directory || compressed > directory - data || (method == 0 && compressed != size)) return invalid();
        total += size;
        if (total > 512u * 1024 * 1024) { error = "Expanded workbook exceeds 512 MiB"; return {}; }
        const auto packed = s.substr(data, compressed);
        Text entry;
        if (method == 8) {
            if (!inflate(packed,size,entry)) return invalid();
        } else entry.assign(packed);
        if (crc32(entry) != crc) { error = "ZIP CRC mismatch: " + name; return {}; }
        if (!files.emplace(name,std::move(entry)).second) return invalid();
    }
    if (p != end) return invalid();
    return files;
}

Text writeZip(const ZipFiles& files, Text& error) {
    error.clear();
    size_t localSize = 0, directorySize = 0;
    for (const auto& [name,data] : files) {
        localSize += 30 + name.size() + data.size();
        directorySize += 46 + name.size();
        if (name.size() > UINT16_MAX || localSize > UINT32_MAX || directorySize > UINT32_MAX) {
            error = "ZIP32 size exceeded"; return {};
        }
    }
    if (files.size() > UINT16_MAX) { error = "ZIP32 size exceeded"; return {}; }
    Text out, dir;
    out.reserve(localSize+directorySize+22);
    dir.reserve(directorySize);
    for (const auto& [name, data] : files) {
        const size_t offset = out.size();
        const auto crc = crc32(data);
        Text fields;
        put(fields,20,2); put(fields,0x800,2); put(fields,0,2);
        put(fields,0,2); put(fields,33,2); // January 1, 1980, deterministic DOS timestamp.
        put(fields,crc,4); put(fields,data.size(),4); put(fields,data.size(),4);
        put(fields,name.size(),2); put(fields,0,2);
        put(out,0x04034b50,4); out += fields; out += name; out += data;
        put(dir,0x02014b50,4); put(dir,20,2); dir += fields;
        put(dir,0,2); put(dir,0,2); put(dir,0,2); put(dir,0,4); put(dir,offset,4); dir += name;
    }
    const size_t offset = out.size();
    out += dir;
    put(out,0x06054b50,4); put(out,0,4); put(out,files.size(),2); put(out,files.size(),2);
    put(out,dir.size(),4); put(out,offset,4); put(out,0,2);
    return out;
}
}
