#include "studio_impl.h"
#include "platform/files.h"

namespace px {
using namespace ui;
namespace {
bool sameGroup(const Result& a, const Result& b) {
    return a.cohort == b.cohort && a.substrate == b.substrate;
}
bool failed(const Result& r) {
    return r.analysis.metrics.empty() && !r.analysis.diagnostics.empty();
}
Device* tlmMember(Workspace& w, size_t row, const Result& group) {
    const auto& r = w.results[row];
    return r.family == "TLM" && !r.source.empty() && sameGroup(r, group) ? w.device(row) : nullptr;
}
Str diagnostic(const Result& r) {
    if (!r.analysis.diagnostics.empty()) return r.analysis.diagnostics.front();
    for (const auto& m : r.analysis.metrics)
        if (!m.reason.empty() && (m.status == "Warn" || m.status == "Err")) return m.reason;
    return {};
}
size_t fitLine(DirectWriteMeasurer& measure, Str text, float width, float size) {
    text = text.substr(0, text.find_first_of("\r\n"));
    auto fits = [&](size_t end) {
        return measure.layout(text.substr(0, end), size, false).advance <= width;
    };
    size_t lo = 0, hi = text.size();
    if (fits(hi)) return hi;
    while (lo < hi) {
        const auto mid = lo + (hi - lo + 1) / 2;
        auto end = mid;
        while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) ++end;
        if (fits(end))
            lo = end;
        else
            hi = mid - 1;
    }
    const auto space = text.rfind(' ', lo);
    return space == Str::npos || space == 0 ? lo : space;
}
Geometry geometryAt(Workspace& w, size_t row) {
    auto* c = w.cohort(row);
    if (!c) return {};
    if (auto* d = w.device(row)) return inheritGeometry(c->geometry, d->geometry);
    Geometry g = c->geometry;
    bool first = true;
    for (size_t k = 0; k < w.results.size(); ++k) {
        auto* d = tlmMember(w, k, w.results[row]);
        if (!d) continue;
        auto member = inheritGeometry(c->geometry, d->geometry);
        if (first)
            g = member;
        else {
            if (g.widthUm != member.widthUm) g.widthUm = missing;
            if (resolvedCi(g) != resolvedCi(member)) {
                g.ci = missing;
                g.ciSource = "Manual";
            }
        }
        first = false;
    }
    return g;
}
double gateVoltage(Str br) {
    double v;
    return br.starts_with("VGS=") && br.ends_with(" V") && parseNumber(br.substr(4, br.size() - 6), v) ? v
                                                                                                       : missing;
}
// Device measurements take precedence over the linked sweep or the cohort average.
Str measuredSource(const Workspace& w, const Result& row, const Device* device, const Settings& lot) {
    bool frequency = false, bias = false;
    for (const auto& r : w.results) {
        if (r.cohort != row.cohort || r.family != "CV") continue;
        if (device && device->geometry.ciSource == "CV") {
            if (!sameDevice(row, r)) continue;
        } else if (!lot.ciPath.empty() && (r.source != lot.ciPath || r.sweep != lot.ciSweep)) continue;
        const auto* ci = findMetric(r, "Ci", {});
        if (!ci || !std::isfinite(ci->value)) continue;
        if (isFrequencySweep(r)) frequency = true;
        else bias = true;
    }
    return frequency ? (bias ? "C–f/V" : "C–f") : "C–V";
}
struct Parameter {
    Field id;
    double Geometry::* member;
};
constexpr Parameter parameters[] = {{Field::width, &Geometry::widthUm},
                                    {Field::length, &Geometry::lengthUm},
                                    {Field::ci, &Geometry::ci},
                                    {Field::area, &Geometry::areaCm2},
                                    {Field::epsilon, &Geometry::epsilonR},
                                    {Field::thickness, &Geometry::thicknessNm},
                                    {Field::gateValue, nullptr},
                                    {Field::fallback, nullptr}};
const Parameter& parameter(Field f) {
    for (const auto& p : parameters)
        if (p.id == f) return p;
    std::abort(); // Only parameter field targets enter this path.
}
double fieldValue(const Geometry& g, const Parameter& p, double gate, double fallback) {
    if (p.id == Field::gateValue) return gate;
    if (p.id == Field::fallback) return fallback;
    return p.id == Field::ci ? resolvedCi(g) : g.*p.member;
}
} // namespace
Text ui::middle(DirectWriteMeasurer& measure, Str name, float width, float size, bool bold) {
    auto fits = [&](Str text) { return measure.layout(text, size, bold).advance <= width; };
    if (fits(name)) return Text(name);
    if (!fits("…")) return {};
    auto shorten = [&](size_t keep) {
        size_t left = (keep + 1) / 2, right = name.size() - keep / 2;
        while (left && (static_cast<unsigned char>(name[left]) & 0xc0) == 0x80) --left;
        while (right < name.size() && (static_cast<unsigned char>(name[right]) & 0xc0) == 0x80) ++right;
        return Text(name.substr(0, left)).append("…").append(name.substr(right));
    };
    size_t low = 0, high = name.size() - 1;
    while (low < high) {
        const auto keep = low + (high - low + 1) / 2;
        if (fits(shorten(keep))) low = keep;
        else high = keep - 1;
    }
    return shorten(low);
}
void Studio::Impl::lists(Workspace& w) {
    devices.clear();
    tree.clear();
    branches.clear();
    activeDevice = 0;
    bool selectedVisible = false;
    auto& rows = w.results;
    if (!s.tlm) {
        for (size_t i = 0; i < rows.size();) {
            size_t end = i + 1;
            while (end < rows.size() && sameDevice(rows[i], rows[end])) ++end;
            if (!rows[i].source.empty()) {
                size_t first = i;
                while (first < end && rows[first].family == "TLM") ++first;
                if (first < end) {
                    if (s.selected >= first && s.selected < end) {
                        selectedVisible = true;
                        activeDevice = devices.size();
                    }
                    devices.push_back({first, end});
                    size_t main = first;
                    for (size_t k = first; k < end; ++k)
                        if (rows[k].family == "Transfer") {
                            main = k;
                            break;
                        }
                    size_t parent = tree.size();
                    tree.push_back({Act::device, main});
                    for (size_t k = first; k < end; ++k) {
                        const auto& a = rows[k];
                        if (a.family == "TLM") continue;
                        if ((a.family == "Output" || a.family == "CV") && !failed(a)) {
                            auto& tag = tree[parent].tags[a.family == "CV"];
                            if (tag == Str::npos) {
                                tag = k;
                                continue;
                            }
                        }
                        if (k != main) tree.push_back({Act::member, k});
                    }
                }
            }
            i = end;
        }
    } else {
        // Aggregate results follow the raw files. A wholly failed group has only raw results.
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].family != "TLM") continue;
            auto head = std::find_if(devices.begin(), devices.end(),
                                     [&](const DeviceRow& d) { return sameGroup(rows[d.first], rows[i]); });
            if (head == devices.end())
                devices.push_back({i, i + 1});
            else if (rows[i].source.empty())
                *head = {i, i + 1};
        }
        for (size_t n = 0; n < devices.size(); ++n) {
            const auto i = devices[n].first;
            const auto& group = rows[i];
            tree.push_back({Act::group, i});
            if (s.selected < rows.size() && sameGroup(rows[s.selected], group) &&
                (rows[s.selected].family == "TLM" || failed(rows[s.selected]))) {
                selectedVisible = true;
                activeDevice = n;
            }
            if (std::find(folded.begin(), folded.end(), i) != folded.end()) continue;
            for (size_t k = 0; k < rows.size(); ++k) {
                auto& r = rows[k];
                if (r.source.empty() || !sameGroup(r, group) || (r.family != "TLM" && !failed(r))) continue;
                tree.push_back({Act::member, k});
            }
        }
    }
    if (!selectedVisible) {
        if (devices.empty())
            s.selected = rows.size();
        else
            selectDevice(w, devices.front().first);
    }
    if (s.selected >= rows.size()) return;
    auto& r = rows[s.selected];
    Str key = r.family == "Transfer" ? "Id" : r.family == "TLM" ? "RtotW" : "Output";
    for (const auto& c : r.analysis.curves)
        if (c.key == key) branches.push_back(c.branch);
    if (gate >= branches.size()) gate = 0;
    if (branchIndex >= branches.size()) branchIndex = 0;
    if (branches.size() < 2) both = false;
}
void Studio::Impl::rail(Workspace& w) {
    auto r = s.layout.rail;
    box(r, bg);
    const float x = 8, ww = r.w - 16;
    label({14, r.y + 13, ww - 60, 20}, "Devices · " + std::to_string(devices.size()) + " loaded", {12, muted, true});
    link(itemRect(r, {8, 6, 42, 28}, true), "Clear", w.session.cohorts.empty() ? Act::none : Act::clear);
    const float top = r.y + 44, rowH = 34;
    const float bottom = r.y + r.h - (s.message.empty() ? 4 : 50);
    railCapacity = std::max(0, static_cast<int>((bottom - top) / rowH));
    if (lastSelected != s.selected && !devices.empty()) scrollSelection();
    lastSelected = s.selected;
    railScroll = std::clamp(railScroll, 0, std::max(0, static_cast<int>(tree.size()) - railCapacity));
    int visible = std::min(railCapacity, static_cast<int>(tree.size()));
    float messageY = top + visible * rowH + 4;
    if (w.session.cohorts.empty()) {
        R drop{x + 4, top, ww - 8, 62};
        add(Mark::fill, drop, drop.contains(pointerX, pointerY) ? colors[selectedFill] : 0x8cffffff, 7);
        add(Mark::stroke, drop, 0xb9cbd4, 7, 1);
        label(insetRect(drop, {4, 9, 4, 30}), "Drop files or folder", {13, primary, true, 1});
        label(insetRect(drop, {4, 32, 4, 6}), "or click to browse", {12, muted, false, 1});
        hit(drop, Act::files);
        messageY = drop.y + drop.h + 6;
    }
    if (visible && tree.size() > size_t(visible)) {
        float scale = rowH * visible / tree.size();
        box({r.w - 4, top + railScroll * scale, 2.5f, visible * scale}, edge, 1);
    }
    for (int j = 0; j < railCapacity && railScroll + j < static_cast<int>(tree.size()); ++j) {
        const auto entry = tree[static_cast<size_t>(railScroll + j)];
        const auto& data = w.results[entry.row];
        const float y = top + j * rowH;
        R item{x, y, ww, rowH - 3};
        bool active =
            s.selected < w.results.size() &&
            (entry.row == s.selected || (entry.act == Act::device && sameDevice(data, w.results[s.selected])));
        if (active) {
            plate(item, white, edge, 7);
            box({x, y + 5, 3, 20}, accent, 1.5f);
        } else if (item.contains(pointerX, pointerY))
            box(item, raised, 7);
        hit(item, entry.act, entry.row);
        auto state = status(data);
        Text name = entry.act == Act::member ? fileName(data.source) : data.device;
        if (entry.act == Act::member && !data.sweep.empty() && data.sweep != name)
            name.append(" · ").append(data.sweep);
        float right = x + ww - 25;
        if (item.contains(pointerX, pointerY)) {
            R remove{right, y + 4, 20, 22};
            bool hover = remove.contains(pointerX, pointerY);
            if (hover) box(remove, selectedFill, 4);
            add(Mark::close, remove, colors[hover ? red : muted]);
            hit(remove, Act::remove, static_cast<size_t>(railScroll + j));
        }
        constexpr Color dots[]{0x3c7c71, 0x5b59b3, 0xf6c663, 0xa51e56};
        add(Mark::dot, {x + 13, y + 15, 0, 0}, dots[int(state)], 3.5f);
        if (entry.act == Act::group) {
            size_t lengths = 0;
            for (auto& c : data.analysis.curves)
                if (c.key == "RtotW") lengths = std::max(lengths, c.points.size());
            bool open = std::find(folded.begin(), folded.end(), entry.row) == folded.end();
            name = fileName(data.substrate);
            if (name.empty() || name == ".") name = "Length series";
            R chevron = itemRect(item, {18, 0, 16, 31});
            add(open ? Mark::downChevron : Mark::rightChevron, chevron, colors[muted]);
            hit(chevron, Act::fold, entry.row);
            bool bad = state == State::warn || state == State::error ||
                       std::any_of(w.results.begin(), w.results.end(), [&](const Result& member) {
                           return sameGroup(member, data) && failed(member);
                       });
            right -= bad ? 36 : 32;
            badge({right, y + 7, 40, 18}, bad ? State::warn : State::ok);
            R title{x + 35, y + 7, right - (x + 35) - 4, 20};
            name.append(" · ").append(std::to_string(lengths)).append(" lengths");
            label(title, middle(measure, name, title.w, 12, true), {12, primary, true});
            continue;
        }
        for (size_t k : entry.tags) {
            if (k != Str::npos) {
                auto& other = w.results[k];
                right -= 31;
                R tag{right, y + 7, 28, 17};
                bool current = s.selected == k;
                box(tag, current ? selectedFill : raised, 4);
                if (current) border(tag, accent, 4);
                label(insetRect(tag, {0, 1, 0, 0}), other.family == "CV" ? (isFrequencySweep(other) ? "C–f" : "C–V") : "Out",
                      {10, current ? primary : muted, true, 1});
                hit(tag, Act::member, k);
            }
        }
        if (state != State::ok) {
            right -= 57;
            badge({right, y + 6, 56, 18}, state);
        }
        float nameX = x + (entry.act == Act::member ? 32 : 23);
        float nameW = right - nameX - 2;
        label({nameX, y + 6, nameW, 20}, middle(measure, name, nameW, 12.5f, active), {12.5f, primary, active});
    }
    Str remaining = s.message;
    for (int k = 0; k < 3 && !remaining.empty(); ++k) {
        const auto start = remaining.find_first_not_of(" \r\n");
        if (start == Str::npos) break;
        remaining.remove_prefix(start);
        const auto cut = fitLine(measure, remaining, ww, 11);
        if (!cut) break;
        label({x, messageY + k * 14, ww, 16}, remaining.substr(0, cut), {11, primary});
        remaining.remove_prefix(cut);
    }
}
void Studio::Impl::inspector(Workspace& w) {
    auto r = s.layout.inspector;
    box(r, mat);
    line(0, r.y, r.w, r.y, edge);
    const float x = r.x + 12, ww = r.w - 24, half = ww / 2;
    float y = r.y + 34;
    const auto g = geometryAt(w, s.selected);
    const bool available = s.selected < w.results.size();
    auto* d = w.device(s.selected);
    bool manualWL = d && std::isfinite(d->geometry.widthUm) && !w.globalWL(*d);
    label({x, r.y + 9, ww - 72, 19}, manualWL ? "Parameters · Manual" : "Parameters · Global",
          {11.5f, muted, true});
    if (!s.tlm) link(itemRect(r, {10, 3, 68, 28}, true), "Apply W/L", available ? Act::apply : Act::none);
    plate({x, y, ww, 64}, white, edge, 8);
    line(x, y + 32, x + ww, y + 32, grid);
    line(x + half, y, x + half, y + (s.tlm ? 64 : 32), grid);
    const double voltage = gate < branches.size() ? gateVoltage(branches[gate]) : missing;
    bool rawLength = s.tlm && available && w.results[s.selected].family == "TLM" && !w.results[s.selected].source.empty();
    bool cvBadge = !s.tlm && g.ciSource == "CV" && std::isfinite(g.ci);
    auto fieldBox = [&](float xx, float wwCell, Field id, Str name, Str unit) {
        R cell{xx, y, wwCell, 32};
        float labelW = measure.advance(name, 11);
        label({xx + 6, y + 8, labelW, 18}, name, {11, muted});
        double number = rawLength && id == Field::length ? w.results[s.selected].lengthUm
                                                         : fieldValue(g, parameter(id), voltage, w.fallbackVds);
        const bool ohmic = id == Field::gateValue && gate < branches.size() && branches[gate] == "Ohmic";
        Text value = ohmic ? Text("Ohmic")
                     : id == Field::fallback && !s.tlm && !std::isfinite(number) ? Text("Auto (Sat)")
                     : fmt(number, 4).append(unit);
        float valueX = xx + 6 + labelW + 6;
        if (id == Field::ci && cvBadge) valueX = xx + 73;
        float valueW = xx + wwCell - 6 - valueX;
        float size = 11.5f;
        auto advance = measure.advance(value, size, true);
        if (advance > valueW) size *= valueW / advance;
        label({valueX, y + 8, valueW, 18}, value, {size, primary, true, 2});
        if (available && !s.readOnly && (id != Field::gateValue || std::isfinite(voltage)))
            hit(cell, Act::edit, static_cast<size_t>(id));
    };
    if (s.tlm) {
        if (rawLength) fieldBox(x, half, Field::length, "L", " µm");
        else fieldBox(x, half, Field::gateValue, "V_{GS}", " V");
        fieldBox(x + half, half, Field::width, "W", " µm");
        y += 32;
        fieldBox(x, half, Field::ci, "C_{ox}", " nF/cm²");
        fieldBox(x + half, half, Field::fallback, "V_{DS} (fb)", " V");
        return;
    }
    fieldBox(x, half, Field::width, "W", " µm");
    fieldBox(x + half, half, Field::length, "L", " µm");
    y += 32;
    fieldBox(x, ww, Field::ci, "C_{ox}", " nF/cm²");
    if (cvBadge) {
        R pill{x + 34, y + 7, 33, 18};
        box(pill, okFill, 4);
        label(insetRect(pill, {0, 1, 0, 2}), measuredSource(w, w.results[s.selected], d, w.cohort(s.selected)->geometry),
              {10, primary, true, 1});
    }
    y += 37;
    if (available && w.results[s.selected].family == "CV") {
        plate({x, y, half - 3, 32}, white, edge, 6);
        fieldBox(x, half - 3, Field::area, "Area", " cm²");
    } else if (available && w.results[s.selected].family == "Transfer" &&
             (w.results[s.selected].condition.empty() || w.results[s.selected].condition.starts_with("Fallback"))) {
        plate({x, y, half - 3, 32}, white, edge, 6);
        fieldBox(x, half - 3, Field::fallback, "V_{DS}", " V");
    } else if (available) {
        auto condition = branchName(w.results[s.selected].condition);
        label({x, y + 8, half - 3, 20}, condition, {11, muted});
    }
    R stack{x + half, y, half, 32};
    if (stack.contains(pointerX, pointerY)) box(stack, selectedFill, 4);
    auto stackW = measure.advance("Stack calc", 11.5f, true);
    auto stackX = stack.x + (half - stackW - 17) / 2;
    label({stackX, y + 8, stackW, 17}, "Stack calc", {11.5f, shade, true});
    add(stackOpen ? Mark::downChevron : Mark::rightChevron, {stackX + stackW + 5, y, 12, 32}, colors[shade]);
    hit(stack, Act::source);
    if (stackOpen) {
        y += 38;
        plate({x, y, ww, 32}, white, edge, 7);
        line(x + half, y, x + half, y + 32, grid);
        fieldBox(x, half, Field::epsilon, "ε_{r}", "");
        fieldBox(x + half, half, Field::thickness, "t", " nm");
        y += 36;
        if (available) button({x, y, ww, 24}, "Apply", Act::estimate);
    }
}
StudioAction Studio::Impl::dataAction(Workspace& w, const Target& t) {
    if (t.act == Act::fold) {
        const auto pos = std::find(folded.begin(), folded.end(), t.index);
        if (pos == folded.end())
            folded.push_back(t.index);
        else
            folded.erase(pos);
    } else if (t.act == Act::member || t.act == Act::device || t.act == Act::group || t.act == Act::row) {
        if (t.act == Act::member) {
            select(t.index);
            if (!s.tlm) s.mode = w.results[t.index].family == "Output" ? 1 : 0;
        } else if (t.act == Act::row) {
            const auto previous = branchIndex;
            select(t.index);
            branchIndex = previous;
            gate = t.series;
        } else
            selectDevice(w, t.index);
        const auto& result = w.results[s.selected];
        s.message = diagnosticText(diagnostic(result));
        if (!result.sweep.empty() && !s.message.empty()) s.message = result.sweep + " · " + s.message;
    } else if (t.act == Act::source) {
        stackOpen = !stackOpen;
    } else if (s.readOnly) {
        return StudioAction::none;
    } else if (t.act == Act::clear) {
        w = {};
        s.message.clear();
        folded.clear();
        railScroll = tableScroll = 0;
        s.sessionName.clear();
        select(0);
        return StudioAction::cleared;
    } else if (t.act == Act::remove) {
        const auto entry = tree[t.index];
        if (entry.act == Act::group) {
            // remove() rebuilds the results; resolve each source again rather than keeping stale row indices.
            Text group = w.results[entry.row].substrate, lot = w.results[entry.row].cohort;
            for (;;) {
                auto it = std::find_if(w.results.begin(), w.results.end(), [&](const Result& a) {
                    return a.cohort == lot && a.substrate == group && a.family == "TLM" && !a.source.empty();
                });
                if (it == w.results.end()) break;
                size_t before = w.results.size();
                w.remove(static_cast<size_t>(it - w.results.begin()), false);
                if (w.results.size() >= before) break;
            }
        } else
            w.remove(entry.row, entry.act == Act::device);
        folded.clear();
        select(std::min(s.selected, w.results.size()));
    } else if (t.act == Act::edit) {
        const auto id = static_cast<Field>(t.index);
        const double voltage = gate < branches.size() ? gateVoltage(branches[gate]) : missing;
        const double v = s.tlm && id == Field::length ? w.results[s.selected].lengthUm
                           : id == Field::referenceHz ? w.referenceHz
                           : fieldValue(geometryAt(w, s.selected), parameter(id), voltage, w.fallbackVds);
        setField(id, t.r, std::isfinite(v) ? number(v) : Text{});
        return StudioAction::edit;
    } else if (t.act == Act::estimate) {
        if (auto* d = w.device(s.selected)) {
            auto g = geometryAt(w, s.selected);
            g.ciSource = "Stack";
            if (!std::isfinite(resolvedCi(g)))
                s.message = "Enter dielectric constant and thickness first.";
            else {
                d->geometry.ci = missing;
                d->geometry.ciSource = "Stack";
                d->geometry.ciPath.clear();
                d->geometry.ciSweep.clear();
                w.recompute();
            }
        }
    } else if (t.act == Act::applyCi) {
        w.applyCi(s.selected, s.message);
    } else if (t.act == Act::apply && w.device(s.selected)) {
        const auto g = geometryAt(w, s.selected);
        if (!(g.widthUm > 0 && g.lengthUm > 0))
            s.message = "Enter positive W and L first.";
        else {
            for (const auto& row : devices) {
                auto* d = w.device(row.first);
                if (d) {
                    d->geometry.widthUm = g.widthUm;
                    d->geometry.lengthUm = g.lengthUm;
                    w.markGlobalWL(*d, true);
                }
            }
            w.recompute();
        }
    }
    touch();
    return StudioAction::none;
}
bool Studio::Impl::commitData(Workspace& w, Str value, Text& error) {
    if (s.readOnly || s.selected >= w.results.size()) {
        error = "Select an available measurement.";
        return false;
    }
    if (field == Field::fallback && value.empty()) return w.setFallbackVds(missing, error);
    double v;
    if (!parseNumber(value, v) || !std::isfinite(v) ||
        (field == Field::fallback ? v == 0 : field != Field::gateValue && v <= 0)) {
        error = field == Field::gateValue  ? "Enter a measured gate voltage."
                : field == Field::fallback ? "Enter a nonzero drain bias, or clear the field."
                                           : "Enter a finite positive number.";
        return false;
    }
    if (field == Field::fallback) return w.setFallbackVds(v, error);
    if (field == Field::referenceHz) return w.setReferenceHz(v, error);
    if (s.tlm && field == Field::length) return w.setLengthUm(s.selected, v, error);
    if (field == Field::gateValue) {
        double distance = INFINITY;
        for (size_t i = 0; i < branches.size(); ++i) {
            const double delta = std::abs(gateVoltage(branches[i]) - v);
            if (delta < distance) {
                distance = delta;
                gate = i;
            }
        }
        if (!std::isfinite(distance)) error = "This series has no measured gate voltages.";
        return error.empty();
    }
    auto assign = [&](Device& d) {
        auto& g = d.geometry;
        g.*parameter(field).member = v;
        if (field == Field::width || field == Field::length) w.markGlobalWL(d, false);
        if (field == Field::ci) {
            g.ciSource = "Manual";
            g.ciPath.clear();
            g.ciSweep.clear();
        }
    };
    if (auto* d = w.device(s.selected))
        assign(*d);
    else {
        for (size_t i = 0; i < w.results.size(); ++i) {
            if (auto* member = tlmMember(w, i, w.results[s.selected])) assign(*member);
        }
    }
    w.recompute();
    return true;
}
} // namespace px
