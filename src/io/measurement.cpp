#include "measurement.h"
#include "workbook.h"
#include "../core/numeric.h"
#include "../core/utf.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace px {
namespace {
using View = std::string_view;
using Row = std::span<const View>;
using Meta = decltype(Sweep::meta);
View trim(View s) {
    const auto i = s.find_first_not_of(" \t\r\n");
    if (i == s.npos) return {};
    return s.substr(i,s.find_last_not_of(" \t\r\n")-i+1);
}
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c+'a'-'A') : c; }
bool same(View s, View t) {
    return s.size() == t.size() && std::equal(s.begin(),s.end(),t.begin(),
        [](char a,char b){ return lower(a) == lower(b); });
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
Text key(View s) {
    Text out;
    for (char c : s) if (letter(c) || digit(c)) out += lower(c);
    return out;
}
Role roleOf(View label) {
    Text k;
    while (!label.empty()) {
        const auto open = label.find_first_of("([{");
        k += key(label.substr(0,open));
        if (open == label.npos) break;
        const auto close = label.find_first_of(")]}",open+1);
        if (close == label.npos) break;
        label.remove_prefix(close+1);
    }
    static constexpr std::pair<View,Role> names[] = {
        {"vg",Role::VG},{"vgs",Role::VG},{"gatev",Role::VG},{"gatevoltage",Role::VG},
        {"v",Role::VG},{"voltage",Role::VG},{"voltagev",Role::VG},{"biasv",Role::VG},{"vbias",Role::VG},
        {"vd",Role::VD},{"vds",Role::VD},{"drainv",Role::VD},{"drainvoltage",Role::VD},
        {"id",Role::ID},{"ids",Role::ID},{"draini",Role::ID},{"draincurrent",Role::ID},{"absid",Role::ID},
        {"ig",Role::IG},{"gatei",Role::IG},{"gatecurrent",Role::IG},{"absig",Role::IG},
        {"is",Role::IS},{"sourcei",Role::IS},{"sourcecurrent",Role::IS},{"absis",Role::IS},
        {"c",Role::C},{"cf",Role::C},{"cp",Role::C},{"cpf",Role::C},{"cs",Role::C},{"csf",Role::C},
        {"capacitance",Role::C},{"capacitancef",Role::C},{"g",Role::G},{"gp",Role::G},{"conductance",Role::G},
        {"f",Role::F},{"freq",Role::F},{"frequency",Role::F},{"frequencyhz",Role::F},{"freqhz",Role::F}
    };
    for (auto [name,role] : names) if (k == name) return role;
    return Role::Unknown;
}
double unitScale(View u, Role role) {
    const View base = role == Role::C ? "F" : role == Role::G ? "S" : role == Role::F ? "Hz" :
                      role == Role::VG || role == Role::VD ? "V" : "A";
    if (u.size() >= base.size() && same(u.substr(u.size()-base.size()),base)) {
        u.remove_suffix(base.size());
        if (u.empty()) return 1;
        if (u == "f") return 1e-15;
        if (u == "p") return 1e-12;
        if (u == "n") return 1e-9;
        if (u == "u" || u == "µ" || u == "μ") return 1e-6;
        if (u == "m") return 1e-3;
        if (u == "k" || u == "K") return 1e3;
        if (u == "M") return 1e6;
        if (u == "G") return 1e9;
    }
    return missing;
}
double scaleFor(View label, Role role, Text& error) {
    const auto p = label.find_first_of("([{");
    if (p == label.npos) return 1;
    const auto end = label.find_first_of(")]}",p+1);
    if (end == label.npos) { error = "Unclosed unit in column " + Text(label); return missing; }
    const double scale = unitScale(trim(label.substr(p+1,end-p-1)),role);
    if (!std::isfinite(scale)) error = "Unsupported unit in column " + Text(label);
    return scale;
}
double areaCm2(View unit) {
    for (View exponent : {"^2","²","2"}) if (unit.ends_with(exponent)) {
        unit.remove_suffix(exponent.size());
        if (unit == "cm") return 1;
        if (unit == "mm") return 1e-2;
        if (unit == "um" || unit == "µm" || unit == "μm") return 1e-8;
        if (unit == "m") return 1e4;
        break;
    }
    return missing;
}

// Views point into the source. Allocate only for quote-doubled fields.
class Delimited {
    View data;
    char sep;
    Text unescaped;
public:
    explicit Delimited(View s, char delimiter) : data(s), sep(delimiter) {}
    bool next(Vector<View>& row,Text& error) {
        if (data.empty()) return false;
        row.clear();
        const size_t before = data.size();
        bool doubled = false;
        for (;;) {
            View value;
            while (data.starts_with(' ')) data.remove_prefix(1);
            if (data.starts_with('"')) {
                data.remove_prefix(1);
                size_t p = 0;
                for (;;) {
                    p = data.find('"',p);
                    if (p == data.npos) { error = "Unterminated quoted cell"; return false; }
                    if (p+1 == data.size() || data[p+1] != '"') break;
                    doubled = true;
                    p += 2;
                }
                value = data.substr(0,p);
                data.remove_prefix(p+1);
                while (data.starts_with(' ')) data.remove_prefix(1);
            } else {
                const char stops[] = {sep,'\r','\n',0};
                value = data.substr(0,data.find_first_of(stops));
                data.remove_prefix(value.size());
            }
            row.push_back(trim(value));
            if (data.empty()) break;
            const char end = data.front();
            data.remove_prefix(1);
            if (end == sep) continue;
            if (end == '\r' && data.starts_with('\n')) data.remove_prefix(1);
            if (end == '\r' || end == '\n') break;
            error = "Unexpected text after quoted cell";
            return false;
        }
        if (doubled) {
            unescaped.clear();
            unescaped.reserve(before-data.size());
            for (auto& field : row) if (field.find("\"\"") != View::npos) {
                const auto start = unescaped.size();
                for (size_t i = 0; i < field.size(); ++i) {
                    unescaped += field[i];
                    if (field[i] == '"' && i+1 < field.size() && field[i+1] == '"') ++i;
                }
                field = View(unescaped).substr(start);
            }
        }
        return true;
    }
};

Text suffix(View path) {
    Text e(path.substr(path.rfind('.') == path.npos ? path.size() : path.rfind('.')));
    for (auto& c : e) c = lower(c);
    return e;
}
double lengthToken(View part) {
    double x;
    for (size_t i = 0; i < part.size(); ++i) {
        if (i && (letter(part[i-1]) || digit(part[i-1]))) continue;
        size_t start = i;
        const bool prefixed = lower(part[start]) == 'l';
        if (prefixed) {
            ++start;
            if (start < part.size() && (part[start] == '=' || part[start] == '_')) ++start;
        }
        size_t end = start;
        while (end < part.size() && (digit(part[end]) || part[end] == '.')) ++end;
        if (end == start || !parseNumber(part.substr(start,end-start),x) || x <= 0) continue;
        bool unit = false;
        for (View u : {"um","µm","μm"}) if (same(part.substr(end,u.size()),u)) {
            end += u.size();
            unit = true;
            break;
        }
        if ((prefixed || unit) && (end == part.size() || (!letter(part[end]) && !digit(part[end])))) return x;
    }
    return missing;
}
}

double channelLengthFromPath(std::string_view filename, bool allowNumericParent) {
    bool folder = false;
    double numeric = missing;
    for (;;) {
        const auto slash = filename.find_last_of("/\\");
        auto part = slash == filename.npos ? filename : filename.substr(slash+1);
        if (!folder) {
            const auto dot = part.rfind('.');
            if (dot != part.npos && dot+1 < part.size() && letter(part[dot+1])) part = part.substr(0,dot);
        }
        const double l = lengthToken(part);
        if (std::isfinite(l)) return l;
        if (folder && allowNumericParent) {
            if (!parseNumber(part,numeric) || numeric <= 0) numeric = missing;
            allowNumericParent = false;
        }
        if (slash == filename.npos) return numeric;
        filename = filename.substr(0,slash);
        folder = true;
    }
}

namespace {
struct Setup {
    Meta meta;
    Vector<Text> channels, biases;
    void add(Row row) {
        if (row.empty()) return;
        const View tag = row[0];
        if (same(tag,"PrimitiveTest") || same(tag,"AnalysisSetup") ||
            same(tag,"Dimension1") || same(tag,"Dimension2")) return;
        if (same(tag,"SetupParameters") || same(tag,"SetupParameter") ||
            same(tag,"TestParameter") || same(tag,"MetaData")) row = row.subspan(1);
        if (row.size() < 2 || row[0].empty()) return;
        const auto open = row[0].find_first_of("([{");
        const auto label = key(row[0].substr(0,open));
        View unit;
        if (open != View::npos) {
            const auto close = row[0].find_first_of(")]}",open+1);
            if (close != View::npos) unit = trim(row[0].substr(open+1,close-open-1));
        }
        const auto values = row.subspan(1);
        Text joined(values[0]);
        for (auto v : values.subspan(1)) { joined += ", "; joined += v; }
        meta[Text(row[0])] = std::move(joined);
        if (label == "channelvname") channels.assign(values.begin(),values.end());
        if (label == "measurementbiassource") biases.assign(values.begin(),values.end());
        View field;
        if (label == "measurementbias" && values.size() >= 2) {
            const Role role = roleOf(values[0]);
            if (role == Role::VG) field = "VGS";
            if (role == Role::VD) field = "VDS";
        } else if (label == "vd" || label == "vds" || label == "fixedvds" || label == "measurementbiasvds" ||
                   label == "measurementbiasvd") field = "VDS";
        else if (label == "vg" || label == "vgs" || label == "fixedvgs" || label == "measurementbiasvgs" ||
                 label == "measurementbiasvg") field = "VGS";
        else if (label == "vgsstep" || label == "vgstep" || label.ends_with("secondarystep") ||
                 label.ends_with("vgsstep")) field = "VGS_step";
        else if (label == "f" || label.ends_with("frequency") || label.ends_with("frequencyhz")) field = "frequency_Hz";
        else if (label.ends_with("integrationtime")) field = "integration_time";
        else if (label.ends_with("timestamp") || label == "datetime" || label == "measurementtime") field = "timestamp";
        else if (label == "l" || label == "length" || label == "lum" ||
                 label == "channellength" || label == "channellengthum") field = "L_um";
        else if (label == "w" || label == "width" || label == "wum" || label == "channelwidth" ||
                 label == "channelwidthum") field = "W_um";
        else if (label == "area" || label == "areacm2" || label == "areacm" || label == "gatearea") field = "area_cm2";
        else if (label == "ci" || label == "cinfcm2" || label == "cinfcm") field = "Ci";
        if (!field.empty()) {
            auto value = label == "measurementbias" ? values[1] : values[0];
            meta[Text(field)] = value;
            if (field == "integration_time" || field == "timestamp") return;
            double x = missing;
            if (unit.empty() && label != "measurementbias" && values.size() == 2 &&
                !values[1].empty() && !parseNumber(values[1],x)) unit = values[1];
            if (!parseNumber(value,x)) {
                const auto p = value.find_first_not_of("+-0123456789.eE");
                if (p == value.npos || !parseNumber(value.substr(0,p),x)) return;
                unit = trim(value.substr(p));
                value = value.substr(0,p);
            }
            if (unit.empty()) return;
            double factor = missing;
            if (field == "L_um" || field == "W_um") {
                if (unit == "um" || unit == "µm" || unit == "μm") factor = 1;
                else if (unit == "nm") factor = 0.001;
                else if (unit == "mm") factor = 1000;
                else if (unit == "cm") factor = 10000;
                else if (unit == "m") factor = 1e6;
            } else if (field == "area_cm2") factor = areaCm2(unit);
            else if (field == "Ci") {
                const auto slash = unit.find('/');
                if (slash != unit.npos) factor = unitScale(trim(unit.substr(0,slash)),Role::C) *
                    1e9 / areaCm2(trim(unit.substr(slash+1)));
            } else factor = unitScale(unit,field == "frequency_Hz" ? Role::F : Role::VG);
            const auto scaled = x*factor;
            meta[Text(field)] = std::isfinite(scaled) ? number(scaled) : Text(value)+" "+Text(unit);
        }
    }
    Meta finish() const {
        Meta m = meta;
        for (size_t i = 0; i < std::min(channels.size(),biases.size()); ++i) {
            const auto r = roleOf(channels[i]);
            double v;
            if ((r == Role::VD || r == Role::VG) && parseNumber(biases[i],v))
                m[r == Role::VD ? "VDS" : "VGS"] = number(v);
        }
        return m;
    }
};
struct Columns {
    struct Binding { size_t pos; double scale; size_t bad = 0, firstBad = 0; };
    Vector<Binding> indices;
    bool header(Row row, Sweep& s, bool explicitHeader,Text& error) {
        size_t matches = 0;
        for (auto label : row) if (roleOf(label) != Role::Unknown) ++matches;
        if (matches < 2 && !explicitHeader) return false;
        if (matches == 0) { error = "DataName header has no recognized measurement columns"; return false; }
        std::array<View,8> seen{};
        for (size_t i = 0; i < row.size(); ++i) {
            const Role r = roleOf(row[i]);
            if (r == Role::Unknown) continue;
            auto& first = seen[static_cast<size_t>(r)];
            if (!first.empty()) {
                error = "Ambiguous columns '" + Text(first) + "' and '" + Text(row[i]) + "'";
                return false;
            }
            first = row[i];
            const double scale = scaleFor(row[i],r,error);
            if (!error.empty()) return false;
            indices.push_back({i,scale});
            s.columns.push_back({r,Text(row[i]),{}});
        }
        return true;
    }
    void sample(Row row, size_t line, Sweep& sweep) {
        for (size_t j = 0; j < indices.size(); ++j) {
            auto& binding = indices[j];
            double x = missing;
            if (binding.pos < row.size() && parseNumber(row[binding.pos],x)) x *= binding.scale;
            auto& c = sweep.columns[j];
            if (!std::isfinite(x)) {
                x = missing;
                if (!binding.bad++) binding.firstBad = line;
            }
            c.values.push_back(x);
        }
    }
    void finish(Sweep& s) const {
        for (size_t i = 0; i < s.columns.size(); ++i) {
            const auto& b = indices[i];
            if (b.bad) s.diagnostics.push_back(s.columns[i].label + ": " + std::to_string(b.bad) +
                " missing or non-finite value(s), first at row " + std::to_string(b.firstBad));
        }
        if (!s.columns.empty() && s.columns.front().values.empty()) s.diagnostics.emplace_back("Header has no data rows");
    }
};
Vector<Sweep> textSweeps(View bytes, View filename, const Text& ext,Text& error) {
    if (!validUtf8(bytes)) { error = invalidUnicode; return {}; }
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    const auto sample = bytes.substr(0,65536);
    int tabs = 0, commas = 0;
    bool quoted = false;
    for (char c : sample) {
        if (c == '"') quoted = !quoted;
        else if (!quoted && c == '\t') ++tabs;
        else if (!quoted && c == ',') ++commas;
    }
    const char sep = ext == ".tsv" || tabs > commas ? '\t' : ',';
    Delimited file(bytes,sep);
    Vector<View> row;
    Vector<Sweep> sweeps;
    Setup setup;
    Columns columns;
    size_t line = 0;
    bool easy = false, pending = false, first = true, data = false;
    auto add = [&](Text name) -> Sweep& {
        if (!sweeps.empty()) columns.finish(sweeps.back());
        const Text title = name;
        for (size_t n = 2; std::any_of(sweeps.begin(),sweeps.end(),[&](auto& s){return s.name == name;}); ++n)
            name = title+" ["+std::to_string(n)+"]";
        sweeps.emplace_back();
        sweeps.back().name = std::move(name);
        sweeps.back().meta = setup.finish();
        columns.indices.clear();
        return sweeps.back();
    };
    while (file.next(row,error)) {
        ++line;
        if (row.size() == 1 && row.front().empty()) continue;
        const View tag = row.front();
        if (first) { easy = same(tag,"SetupTitle"); first = false; }
        if (easy) {
            if (same(tag,"SetupTitle")) {
                if (pending) add("Setup").diagnostics.emplace_back("SetupTitle has no DataName block");
                setup = {};
                data = false;
                pending = true;
                setup.add(row);
            } else if (same(tag,"DataName")) {
                auto title = setup.meta.find("SetupTitle");
                auto& s = add(title != setup.meta.end() ? title->second : "Sweep "+std::to_string(sweeps.size()+1));
                pending = false;
                data = true;
                Text headerError;
                if (!columns.header(Row(row).subspan(1),s,true,headerError)) {
                    s.columns.clear(); columns.indices.clear();
                    s.diagnostics.push_back(std::move(headerError));
                }
            } else if (same(tag,"DataValue")) {
                if (!data) {
                    add("DataValue").diagnostics.emplace_back("DataValue precedes DataName");
                    data = true;
                    pending = false;
                }
                columns.sample(Row(row).subspan(1),line,sweeps.back());
            } else setup.add(row);
        } else if (!data) {
            if (line > 200) break;
            Sweep s;
            if (columns.header(row,s,false,error)) {
                s.name = filename.substr(filename.find_last_of("/\\")+1);
                s.meta = setup.finish();
                sweeps.push_back(std::move(s));
                data = true;
            } else if (!error.empty()) return {};
            else setup.add(row);
        } else columns.sample(row,line,sweeps.back());
    }
    if (!error.empty()) return {};
    if (pending) add("Setup").diagnostics.emplace_back("SetupTitle has no DataName block");
    if (sweeps.empty()) error = "No measurement header in the first 200 rows";
    if (!sweeps.empty()) columns.finish(sweeps.back());
    return sweeps;
}

Vector<Text> cellText(const Vector<Cell>& cells) {
    Vector<Text> out;
    out.reserve(cells.size());
    for (auto& cell : cells) {
        if (auto v = std::get_if<double>(&cell)) out.push_back(number(*v));
        else if (auto s = std::get_if<Text>(&cell)) out.push_back(*s);
        else out.emplace_back();
    }
    return out;
}
Vector<View> views(const Vector<Text>& cells) {
    Vector<View> out;
    out.reserve(cells.size());
    for (auto& cell : cells) out.push_back(trim(cell));
    return out;
}
bool named(View sheet, View prefix) {
    return sheet.size() >= prefix.size() && same(sheet.substr(0,prefix.size()),prefix) &&
        (sheet.size() == prefix.size() || sheet[prefix.size()] == '(' || sheet[prefix.size()] == ' ');
}
Vector<Sweep> bookSweeps(View bytes,Text& error) {
    const auto book = readWorkbook(bytes,error);
    if (!error.empty()) return {};
    Vector<Sweep> out;
    for (const auto& sheet : book) {
        if (named(sheet.name,"Setup")) continue;
        Setup setup;
        if (named(sheet.name,"List")) {
            for (const auto& config : book) if (named(config.name,"Setup") &&
                same(trim(View(config.name).substr(5)),trim(View(sheet.name).substr(4)))) {
                for (const auto& row : config.rows) setup.add(views(cellText(row)));
            }
        }
        auto& s = out.emplace_back();
        s.name = sheet.name;
        Columns columns;
        Text headerError;
        for (size_t i = 0; i < sheet.rows.size(); ++i) {
            const auto cells = cellText(sheet.rows[i]);
            const auto row = views(cells);
            if (s.columns.empty()) {
                if (i >= 200) break;
                if (!columns.header(row,s,false,headerError)) {
                    if (!headerError.empty()) break;
                    setup.add(row);
                }
            } else columns.sample(row,i+1,s);
        }
        if (!headerError.empty()) {
            s.columns.clear();
            s.diagnostics.push_back(std::move(headerError));
        } else if (s.columns.empty()) s.diagnostics.emplace_back("No measurement header in the first 200 rows");
        columns.finish(s);
        s.meta = setup.finish();
    }
    if (out.empty()) error = "Workbook contains only setup sheets";
    return out;
}
}

Vector<Sweep> readMeasurement(std::string_view filename, std::string_view bytes,Text& error) {
    error.clear();
    const auto ext = suffix(filename);
    Vector<Sweep> sweeps;
    if (ext == ".xlsx") sweeps = bookSweeps(bytes,error);
    else if (ext == ".csv" || ext == ".tsv" || ext == ".txt" || ext == ".dat")
        sweeps = textSweeps(bytes,filename,ext,error);
    else { error = "Unsupported measurement file extension: "+ext; return {}; }
    const double l = channelLengthFromPath(filename);
    if (std::isfinite(l)) for (auto& s : sweeps)
        if (s.meta.emplace("L_um",number(l)).second) s.diagnostics.emplace_back("L inferred from path");
    return sweeps;
}
}
