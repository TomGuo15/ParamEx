#include "json.h"
#include "numeric.h"
#include "utf.h"

namespace px {
bool Json::require(Kind type, Text& error) const {
    if (kind == type) return true;
    if (error.empty()) error = "Unexpected JSON value type for field " + name;
    return false;
}
const Json* Json::find(std::string_view key) const {
    if (kind != Object) return nullptr;
    for (const auto& member : children) if (!member.taken && member.name == key) return &member;
    return nullptr;
}
Json* Json::take(std::string_view key, Text& error) {
    if (!error.empty() || !require(Object,error)) return nullptr;
    auto* member = const_cast<Json*>(find(key));
    if (member) member->taken = true;
    return member;
}

namespace {
struct Parser {
    std::string_view input;
    size_t pos = 0;
    Text& error;
    void fail() const { if (error.empty()) error = "invalid JSON at byte "+std::to_string(pos); }
    char peek() const { return pos == input.size() ? '\0' : input[pos]; }
    bool eat(char c) { if (pos == input.size() || peek() != c) return false; ++pos; return true; }
    void space() { while (peek()==' ' || peek()=='\r' || peek()=='\t' || peek()=='\n') ++pos; }
    unsigned hex4() {
        unsigned code = 0;
        for (int i=0;i<4;++i) {
            char c=peek();
            if (c>='0' && c<='9') code = code*16+c-'0';
            else if (c>='A' && c<='F') code = code*16+10+c-'A';
            else if (c>='a' && c<='f') code = code*16+10+c-'a';
            else { fail(); return 0; }
            ++pos;
        }
        return code;
    }
    Text string() {
        if (!eat('"')) { fail(); return {}; }
        Text s;
        while (!eat('"')) {
            if (static_cast<unsigned char>(peek()) < 32) { fail(); return {}; }
            if (!eat('\\')) {
                size_t begin=pos;
                if (nextUtf8(input,pos) == invalidCode) { error = invalidUnicode; return {}; }
                s.append(input.substr(begin,pos-begin));
                continue;
            }
            char c=peek();
            if (pos == input.size()) { fail(); return {}; }
            ++pos;
            switch (c) {
            case '"': case '\\': case '/': s += c; break;
            case 'b': s += '\b'; break;
            case 'f': s += '\f'; break;
            case 'n': s += '\n'; break;
            case 'r': s += '\r'; break;
            case 't': s += '\t'; break;
            case 'u': {
                char32_t code=hex4();
                if (!error.empty()) return {};
                if (code>=0xd800 && code<=0xdbff) {
                    if (!eat('\\') || !eat('u')) { fail(); return {}; }
                    unsigned low=hex4();
                    if (low<0xdc00 || low>0xdfff) { fail(); return {}; }
                    code=0x10000+((code-0xd800)<<10)+low-0xdc00;
                }
                if (!appendUtf8(s,code)) { error = invalidUnicode; return {}; }
                break;
            }
            default: fail(); return {};
            }
        }
        return s;
    }
    bool digit() const { return peek()>='0' && peek()<='9'; }
    void digits() { if (!digit()) fail(); while (digit()) ++pos; }
    Json read(unsigned depth) {
        if (depth>64) { fail(); return Json(); }
        space();
        if (peek()=='"') { Json s(Json::String); s.text=string(); return s; }
        if (eat('{')) {
            Json obj(Json::Object);
            space();
            if (!eat('}')) {
                do {
                    space();
                    auto key=string();
                    space();
                    if (!error.empty() || !eat(':') || obj.find(key)) { fail(); return Json(); }
                    auto& field = obj.children.emplace_back(read(depth+1));
                    if (!error.empty()) return Json();
                    field.name = std::move(key);
                    space();
                } while (eat(','));
                if (!eat('}')) fail();
            }
            return obj;
        }
        if (eat('[')) {
            Json a(Json::Array);
            space();
            if (!eat(']')) {
                do { a.children.push_back(read(depth+1)); if (!error.empty()) return Json(); space(); } while (eat(','));
                if (!eat(']')) fail();
            }
            return a;
        }
        if (input.substr(pos,4)=="true") { pos+=4; return Json(Json::True); }
        if (input.substr(pos,5)=="false") { pos+=5; return Json(Json::False); }
        if (input.substr(pos,4)=="null") { pos+=4; return Json(); }
        size_t start=pos;
        eat('-');
        if (!eat('0')) digits();
        if (eat('.')) digits();
        if (eat('e') || eat('E')) { if (!eat('+')) eat('-'); digits(); }
        Json result(Json::Number);
        if (!parseNumber(input.substr(start,pos-start),result.scalar)) fail();
        return result;
    }
};
}
void appendJsonString(Text& out,std::string_view s,Text& error) {
    static constexpr char hex[]="0123456789abcdef";
    out+='"';
    for (size_t i=0;i<s.size();) {
        size_t begin=i;
        char32_t c=nextUtf8(s,i);
        if (c == invalidCode) { if (error.empty()) error=invalidUnicode; return; }
        if (c=='"' || c=='\\') { out+='\\'; out+=static_cast<char>(c); }
        else if (c<32) { out+="\\u00"; out+=hex[c>>4]; out+=hex[c&15]; }
        else out.append(s.substr(begin,i-begin));
    }
    out+='"';
}
namespace {
void encode(Text& out,const Json& j,Text& error) {
    if (!error.empty()) return;
    switch(j.kind) {
    case Json::Null: out+="null"; break;
    case Json::True: out+="true"; break;
    case Json::False: out+="false"; break;
    case Json::Number: out+=number(j.scalar,error); break;
    case Json::String: appendJsonString(out,j.text,error); break;
    case Json::Array:
        out+='[';
        for (auto& child:j.children) { if (out.back()!='[') out+=','; encode(out,child,error); }
        out+=']'; break;
    case Json::Object:
        out+='{';
        for (auto& child:j.children) {
            if (child.taken) continue;
            if (out.back()!='{') out+=',';
            appendJsonString(out,child.name,error); out+=':'; encode(out,child,error);
        }
        out+='}'; break;
    }
}
}
Json parseJson(std::string_view text,Text& error) {
    error.clear();
    Parser p{text,0,error};
    Json result=p.read(0);
    p.space();
    if (p.pos!=text.size()) p.fail();
    if (!error.empty()) return Json();
    return result;
}
Text writeJson(const Json& json,Text& error) {
    error.clear();
    Text out;
    encode(out,json,error);
    if (!error.empty()) return {};
    return out;
}
}
