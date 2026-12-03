#include "workbook.h"
#include "../core/numeric.h"
#include "../core/utf.h"
#include "../core/zip.h"
#include <algorithm>
#include <charconv>

namespace px {
namespace {
using View = std::string_view;
bool badXml(Text& error) { if (error.empty()) error = "Malformed workbook XML"; return false; }
size_t integer(View text, Text& error, int radix = 10) {
    size_t n = 0;
    const auto end = text.data() + text.size();
    const auto [ptr, err] = std::from_chars(text.data(), end, n, radix);
    if (err != std::errc{} || ptr != end) badXml(error);
    return n;
}
Text decode(View text,Text& error) {
    Text out;
    while (!text.empty()) {
        const auto i = text.find('&');
        out += text.substr(0,i);
        if (i == View::npos) break;
        const auto end = text.find(';', i+1);
        if (end == View::npos) { badXml(error); return {}; }
        auto entity = text.substr(i+1, end-i-1);
        if (entity == "amp") out += '&';
        else if (entity == "lt") out += '<';
        else if (entity == "gt") out += '>';
        else if (entity == "quot") out += '"';
        else if (entity == "apos") out += '\'';
        else if (entity.starts_with('#')) {
            const bool hex = entity.starts_with("#x");
            size_t cp = integer(entity.substr(hex ? 2 : 1), error, hex ? 16 : 10);
            if (cp > 0x10ffff || cp == 0) { badXml(error); return {}; }
            if (!appendUtf8(out,static_cast<char32_t>(cp))) { error = invalidUnicode; return {}; }
        } else { badXml(error); return {}; }
        text.remove_prefix(end+1);
    }
    return out;
}
View trim(View s) {
    const auto i = s.find_first_not_of(" \t\r\n");
    return i == s.npos ? View{} : s.substr(i,s.find_last_not_of(" \t\r\n")-i+1);
}
View local(View name) {
    const auto i = name.find(':');
    return i == name.npos ? name : name.substr(i+1);
}
struct Event {
    enum Kind { Start, End, Content } kind;
    View name, body;
    Text attr(View key,Text& error) const {
        auto rest = trim(body);
        while (!rest.empty()) {
            const auto eq = rest.find('=');
            if (eq == rest.npos) { badXml(error); return {}; }
            const auto k = trim(rest.substr(0,eq));
            rest = trim(rest.substr(eq+1));
            if (rest.empty() || (rest.front() != '"' && rest.front() != '\'')) { badXml(error); return {}; }
            const auto close = rest.find(rest.front(),1);
            if (close == rest.npos) { badXml(error); return {}; }
            if (local(k) == key) return decode(rest.substr(1,close-1),error);
            rest = trim(rest.substr(close+1));
        }
        return {};
    }
};
// Only the OOXML subset used by worksheets is needed. Never resolve external entities.
class Xml {
    View rest, selfClose;
    Vector<View> stack;
public:
    explicit Xml(View s) : rest(s) {}
    bool next(Event& e, Text& error) {
        if (!error.empty()) return false;
        if (!selfClose.empty()) {
            e = {Event::End,selfClose,{}};
            selfClose = {};
            return true;
        }
        while (!rest.empty()) {
            if (rest.front() != '<') {
                auto text = rest.substr(0,rest.find('<'));
                rest.remove_prefix(text.size());
                e = {Event::Content,{},text};
                return true;
            }
            if (rest.starts_with("<?") || rest.starts_with("<!--")) {
                const View terminator = rest.starts_with("<?") ? "?>" : "-->";
                const auto stop = rest.find(terminator);
                if (stop == rest.npos) return badXml(error);
                rest.remove_prefix(stop+terminator.size());
                continue;
            }
            if (rest.starts_with("<!")) return badXml(error);
            size_t stop = 1;
            char quote = 0;
            for (; stop < rest.size(); ++stop) {
                const char c = rest[stop];
                if (quote) { if (c == quote) quote = 0; }
                else if (c == '"' || c == '\'') quote = c;
                else if (c == '>') break;
            }
            if (stop == rest.size()) return badXml(error);
            auto tag = trim(rest.substr(1,stop-1));
            rest.remove_prefix(stop+1);
            if (tag.empty()) return badXml(error);
            if (tag.front() == '/') {
                if (stack.empty() || tag.substr(1) != stack.back()) return badXml(error);
                stack.pop_back();
                e = {Event::End,local(tag.substr(1)),{}};
                return true;
            }
            const bool empty = tag.back() == '/';
            if (empty) tag.remove_suffix(1);
            const auto name = tag.substr(0,tag.find_first_of(" \t\n\r"));
            if (name.empty()) return badXml(error);
            if (empty) selfClose = local(name);
            else stack.push_back(name);
            e = {Event::Start,local(name),tag.substr(name.size())};
            return true;
        }
        if (!stack.empty()) return badXml(error);
        return false;
    }
};

Vector<Text> readStrings(View xml,Text& error) {
    Xml scan(xml);
    Event e{};
    Vector<Text> strings;
    bool text = false, phonetic = false;
    while (scan.next(e,error)) {
        if (e.name == "si" && e.kind == Event::Start) strings.emplace_back();
        if (e.name == "rPh") phonetic = e.kind == Event::Start;
        if (e.name == "t") text = e.kind == Event::Start;
        if (e.kind == Event::Content && text && !phonetic) {
            if (strings.empty()) { badXml(error); return {}; }
            strings.back() += decode(e.body,error);
        }
    }
    return strings;
}
Grid worksheet(View xml, const Vector<Text>& strings,Text& error) {
    Xml scan(xml);
    Event e{};
    Grid grid;
    size_t row = 0, col = 0, allocatedCells = 0;
    Text type, value;
    bool inCell = false, inRow = false, capture = false, phonetic = false;
    while (scan.next(e,error)) {
        if (e.name == "row") {
            if (inCell || (inRow && e.kind == Event::Start)) { badXml(error); return {}; }
            inRow = e.kind == Event::Start;
            if (inRow) {
                const auto r = e.attr("r",error);
                if (!error.empty()) return {};
                row = r.empty() ? grid.size()+1 : integer(r,error);
                if (row <= grid.size() || row > 1048576) { badXml(error); return {}; }
                grid.resize(row);
                col = 0;
            }
        } else if (e.name == "c" && e.kind == Event::Start) {
            if (!inRow || inCell) { badXml(error); return {}; }
            const auto r = e.attr("r",error);
            if (!r.empty()) {
                size_t n = 0, p = 0;
                while (p < r.size() && r[p] >= 'A' && r[p] <= 'Z') {
                    n = n * 26 + (r[p++]-'A'+1);
                    if (n > 16384) { badXml(error); return {}; }
                }
                if (!n || n <= col || integer(View(r).substr(p),error) != row) { badXml(error); return {}; }
                col = n;
            } else ++col;
            if (col > 16384) { badXml(error); return {}; }
            inCell = true;
            value.clear();
            type = e.attr("t",error);
        } else if (inCell) {
            if (e.name == "t" || e.name == "v") capture = e.kind == Event::Start;
            else if (e.name == "rPh") phonetic = e.kind == Event::Start;
            else if (e.kind == Event::Content && capture && !phonetic) value += decode(e.body,error);
            else if (e.name == "c" && e.kind == Event::End) {
                auto& cells = grid[row-1];
                allocatedCells += col-cells.size();
                if (allocatedCells > 16*1024*1024) { error = "Worksheet exceeds 16 million cells"; return {}; }
                cells.resize(col);
                Cell& cell = cells.back();
                if (type == "s") {
                    const size_t n = integer(value,error);
                    if (!error.empty() || n >= strings.size()) { badXml(error); return {}; }
                    cell = strings[n];
                } else if (type == "inlineStr" || type == "str" || type == "e" || type == "d") cell = value;
                else if (!value.empty()) {
                    double v;
                    if ((type.empty() || type == "n") && parseNumber(value,v)) cell = v;
                    else cell = (type == "b" ? "Boolean " : "") + value;
                }
                inCell = false;
            }
        }
    }
    return grid;
}

Text escape(View s,Text& error) {
    if (!validUtf8(s)) { error = invalidUnicode; return {}; }
    Text out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default:
            if (static_cast<unsigned char>(c) < 32 && c != '\t' && c != '\r' && c != '\n')
                { error = "Illegal XML control character"; return {}; }
            out += c;
        }
    }
    return out;
}
constexpr char mainNs[] = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr char relNs[] = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr char relationships[] = "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
constexpr char mime[] = "application/vnd.openxmlformats-officedocument.spreadsheetml.";
Text columnName(size_t col) {
    Text name;
    while (col) { --col; name += char('A'+col%26); col /= 26; }
    std::reverse(name.begin(),name.end());
    return name;
}
void appendParts(Text& target, std::initializer_list<View> pieces) {
    for (auto piece : pieces) target.append(piece);
}
}

Vector<Sheet> readWorkbook(std::string_view bytes,Text& error) {
    auto files = readZip(bytes,error);
    if (!error.empty()) return {};
    auto part = [&](const Text& path) -> View {
        auto it = files.find(path);
        if (it == files.end()) { if (error.empty()) error = "Missing XLSX part: " + path; return {}; }
        if (!validUtf8(it->second)) { error = invalidUnicode; return {}; }
        return it->second;
    };
    Vector<Text> shared;
    ZipFiles sheets;
    Xml rels(part("xl/_rels/workbook.xml.rels"));
    Event e{};
    while (rels.next(e,error)) if (e.kind == Event::Start && e.name == "Relationship") {
        const auto type = e.attr("Type",error);
        if (!type.ends_with("/worksheet") && !type.ends_with("/sharedStrings")) continue;
        if (e.attr("TargetMode",error) == "External") { error = "External worksheet relationship"; return {}; }
        auto target = e.attr("Target",error);
        if (target.starts_with('/')) target.erase(0,1);
        else target = "xl/" + target;
        if (type.ends_with("/worksheet")) sheets.emplace(e.attr("Id",error),std::move(target));
        else shared = readStrings(part(target),error);
    }
    if (!error.empty()) return {};
    Xml book(part("xl/workbook.xml"));
    Vector<Sheet> result;
    while (book.next(e,error)) if (e.kind == Event::Start && e.name == "sheet") {
        const auto name = e.attr("name",error), id = e.attr("id",error);
        if (!error.empty()) return {};
        const auto it = sheets.find(id);
        if (it == sheets.end()) { error = "Missing worksheet relationship for " + name; return {}; }
        result.push_back({name, worksheet(part(it->second),shared,error)});
    }
    if (!error.empty()) return {};
    if (result.empty()) error = "Workbook contains no sheets";
    return result;
}

Text writeWorkbook(const Vector<Sheet>& sheets,Text& error) {
    error.clear();
    if (sheets.empty()) { error = "Workbook requires a worksheet"; return {}; }
    ZipFiles parts;
    Text book;
    appendParts(book,{"<workbook xmlns=\"",mainNs,"\" xmlns:r=\"",relNs,"\"><sheets>"});
    Text rels = relationships;
    Text types = "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>";
    appendParts(types,{"<Override PartName=\"/xl/workbook.xml\" ContentType=\"",mime,"sheet.main+xml\"/>"});
    for (size_t i = 0; i < sheets.size(); ++i) {
        const auto& sheet = sheets[i];
        size_t units = 0;
        for (size_t pos = 0; pos < sheet.name.size();) {
            auto cp = nextUtf8(sheet.name,pos);
            if (cp == invalidCode) { error = invalidUnicode; return {}; }
            units += cp >= 0x10000 ? 2 : 1;
        }
        if (!error.empty()) return {};
        if (sheet.name.empty() || units > 31 ||
            sheet.name.find_first_of("[]:*?/\\") != Text::npos)
            { error = "Invalid worksheet name"; return {}; }
        const auto id = std::to_string(i+1), path = "worksheets/sheet"+id+".xml";
        appendParts(book,{"<sheet name=\"",escape(sheet.name,error),"\" sheetId=\"",id,"\" r:id=\"rId",id,"\"/>"});
        appendParts(rels,{"<Relationship Id=\"rId",id,"\" Type=\"",relNs,"/worksheet\" Target=\"",path,"\"/>"});
        appendParts(types,{"<Override PartName=\"/xl/",path,"\" ContentType=\"",mime,"worksheet+xml\"/>"});
        if (!error.empty()) return {};
        auto& xml = parts["xl/"+path];
        appendParts(xml,{"<worksheet xmlns=\"",mainNs,"\"><sheetData>"});
        if (sheet.rows.size() > 1048576) { error = "Worksheet row limit exceeded"; return {}; }
        for (size_t j = 0; j < sheet.rows.size(); ++j) {
            const auto r = std::to_string(j+1);
            appendParts(xml,{"<row r=\"",r,"\">"});
            const auto& row = sheet.rows[j];
            if (row.size() > 16384) { error = "Worksheet column limit exceeded"; return {}; }
            for (size_t k = 0; k < row.size(); ++k) {
                const bool blank = std::holds_alternative<std::monostate>(row[k]);
                if (blank && k+1 < row.size()) continue;
                appendParts(xml,{"<c r=\"",columnName(k+1),r,"\""});
                if (blank) xml += "/>";
                else if (const auto* v = std::get_if<double>(&row[k])) {
                    auto text = number(*v,error);
                    if (!error.empty()) return {};
                    appendParts(xml,{"><v>",text,"</v></c>"});
                }
                else appendParts(xml,{" t=\"inlineStr\"><is><t xml:space=\"preserve\">",
                    escape(std::get<Text>(row[k]),error),"</t></is></c>"});
            }
            if (!error.empty()) return {};
            xml += "</row>";
        }
        xml += "</sheetData></worksheet>";
    }
    appendParts(parts["_rels/.rels"],{relationships,"<Relationship Id=\"rId1\" Type=\"",relNs,
        "/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"});
    book += "</sheets></workbook>";
    rels += "</Relationships>";
    types += "</Types>";
    parts.emplace("xl/workbook.xml",std::move(book));
    parts.emplace("xl/_rels/workbook.xml.rels",std::move(rels));
    parts.emplace("[Content_Types].xml",std::move(types));
    return writeZip(parts,error);
}
}
