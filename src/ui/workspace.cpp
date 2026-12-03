#include "workspace.h"
#include "platform/files.h"
#include "io/measurement.h"
#include "io/session.h"
#include "platform/fingerprint.h"
#include <algorithm>
#include <cmath>

namespace px {
namespace {
Text lower(Text s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}
Text deviceKey(const Text& p) {
    auto s = lower(fileName(p));
    if (auto ext = s.rfind('.'); ext != s.npos) s.resize(ext);
    for (char& c : s)
        if (c == ' ' || c == '_') c = '-';
    for (std::string_view suffix : {"-output-curve", "-id-vd", "-output"})
        if (s.ends_with(suffix) && s.size() > suffix.size()) return s.substr(0, s.size() - suffix.size());
    if (s.size() > 1 && s.back() == 'o' && s[s.size() - 2] >= '0' && s[s.size() - 2] <= '9') s.pop_back();
    return s;
}
bool lengthFolder(const Text& dir) {
    Text s = lower(fileName(dir));
    if (s.starts_with('l')) s.erase(0, 1);
    if (s.ends_with("um")) s.resize(s.size() - 2);
    double v;
    return parseNumber(s, v) && v > 0;
}
template <class T> T& named(Vector<T>& items, const Text& name) {
    for (auto& item : items)
        if (item.name == name) return item;
    items.emplace_back().name = name;
    return items.back();
}
Cohort& firstCohort(Session& session) {
    if (session.cohorts.empty()) session.cohorts.emplace_back().name = "Cohort";
    return session.cohorts.front();
}
Source& addRaw(Cohort& cohort, const Text& path, const Text& out, Text& error) {
    auto parent = parentPath(path);
    auto group = lengthFolder(parent) ? parentPath(parent) : parent;
    auto& sub = named(cohort.substrates, relativePath(group, out, error));
    auto& device = named(sub.devices, (group != parent ? fileName(parent) + "/" : "") + deviceKey(path));
    auto& file = device.files.emplace_back();
    file.path = relativePath(path, out, error);
    return file;
}
bool measurementExtension(const Text& path) {
    auto pos = path.rfind('.');
    if (pos == path.npos) return false;
    auto ext = lower(path.substr(pos));
    for (auto type : {".csv", ".tsv", ".txt", ".dat", ".xlsx"})
        if (ext == type) return true;
    return false;
}
void rebaseSession(Session& session, const Text& from, const Text& out, Text& error) {
    auto rebase = [&](const Text& ref) { return relativePath(joinPath(from, ref, error), out, error); };
    for (auto& c : session.cohorts) {
        if (!c.geometry.ciPath.empty()) c.geometry.ciPath = rebase(c.geometry.ciPath);
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices) {
                for (auto& f : d.files) {
                    // Older delimited sessions used the original source path as the sweep selector.
                    for (auto& r : d.overrides)
                        if (r.sweep == f.path && (r.source.empty() || r.source == f.path)) {
                            r.source = f.path;
                            r.sweep = fileName(joinPath(from, f.path, error));
                        }
                    f.path = rebase(f.path);
                }
                for (auto& r : d.overrides)
                    if (!r.source.empty()) r.source = rebase(r.source);
            }
    }
}
bool varies(const Vector<double>* values) {
    if (!values) return false;
    double first = missing;
    for (double v : *values)
        if (std::isfinite(v)) {
            if (std::isfinite(first) && std::abs(v - first) > .002) return true;
            if (!std::isfinite(first)) first = v;
        }
    return false;
}
const char* familyOf(const Sweep& s, const Source& f, const Text& path, Text& error) {
    if (!f.family.empty()) {
        auto family = lower(f.family);
        if (family == "cv") return "CV";
        if (family == "transfer") return "Transfer";
        if (family == "output") return "Output";
        if (family == "tlm") return "TLM";
        error = "Unknown assigned family " + f.family;
        return nullptr;
    }
    if (s.get(Role::C)) return "CV";
    auto setup = s.meta.find("SetupTitle");
    auto hint = fileName(path);
    hint += ' ';
    hint += s.name;
    if (setup != s.meta.end()) { hint += ' '; hint += setup->second; }
    hint = lower(std::move(hint));
    const auto parent = parentPath(path);
    const auto folder = fileName(parent);
    double numeric;
    if (hint.find("tlm") != hint.npos || lower(folder).find("tlm") != hint.npos ||
        (lengthFolder(parent) && s.get(Role::ID) && (!parseNumber(folder,numeric) ||
            lower(fileName(parentPath(parent))).find("tlm") != hint.npos)))
        return "TLM";
    if (s.get(Role::ID) && varies(s.get(Role::VD)) && !std::isfinite(fixedDrain(s))) {
        // Stepped gates hold VG constant across the VD ramp in long-form output tables.
        auto vg = s.get(Role::VG), vd = s.get(Role::VD);
        if (!varies(vg) || hint.find("output") != hint.npos || hint.find("id-vd") != hint.npos) return "Output";
        for (size_t i = 1; i < (std::min)(vg->size(), vd->size()); ++i)
            if (std::abs((*vg)[i] - (*vg)[i - 1]) <= .002 && std::abs((*vd)[i] - (*vd)[i - 1]) > .002)
                return "Output";
        error = "Both gate and drain vary without a resolved output step";
        return nullptr;
    }
    if (s.get(Role::VG) && s.get(Role::ID)) return "Transfer";
    if (s.get(Role::VD) && s.get(Role::ID)) return "Output";
    error = "Unrecognized measurement family";
    return nullptr;
}
struct Measurement {
    size_t row;
    const Sweep* sweep;
    const Device* device;
    const Text* path;
    double fileLength;
};
struct Dimension {
    const char* key;
    double Geometry::* value;
};
constexpr Dimension dimensions[] = {{"L_um", &Geometry::lengthUm},
                                    {"W_um", &Geometry::widthUm},
                                    {"area_cm2", &Geometry::areaCm2},
                                    {"Ci", &Geometry::ci}};
void observeGeometry(Geometry& observed, const Sweep& s) {
    for (auto f : dimensions)
        if (auto it = s.meta.find(f.key); it != s.meta.end()) {
            double value;
            if (!parseNumber(it->second, value) || value <= 0) continue;
            auto& previous = observed.*f.value;
            if (!std::isfinite(previous))
                previous = value;
            else if (previous != value)
                previous = -1; // Conflicting blocks retain their local values.
        }
}
void useGeometry(Geometry& target, const Geometry& source) {
    for (auto f : dimensions)
        if (!std::isfinite(target.*f.value) && source.*f.value > 0 &&
            (f.value != &Geometry::ci || target.ciSource.empty()))
            target.*f.value = source.*f.value;
    if (target.ciSource.empty() && std::isfinite(target.ci)) target.ciSource = "Manual";
}
Geometry geometryFor(const Sweep& s, const Cohort& cohort, const Device& device) {
    Geometry g = device.geometry;
    Geometry local;
    observeGeometry(local, s);
    useGeometry(g, local);
    return inheritGeometry(cohort.geometry, g);
}
void useMeasuredCi(Settings& geometry, double value) {
    if (!std::isfinite(value)) return;
    if (geometry.ciSource == "CV" || (geometry.ciSource.empty() && !std::isfinite(resolvedCi(geometry)))) {
        geometry.ciSource = "CV";
        geometry.ci = value;
    }
}
bool covers(const Review& w, const Result& r) {
    return (w.source.empty() || w.source == r.source) && (w.sweep.empty() || w.sweep == r.sweep);
}
void appendReviews(Vector<Override>& reviews, const Device& d, const Result& r) {
    for (const auto& w : d.overrides)
        if (covers(w, r)) reviews.push_back(w);
}
Analysis fitMeasurement(const Sweep& sweep, const Result& r, const Cohort& c, const Device& d,
                        double referenceHz, const Override* draft = nullptr) {
    Vector<Override> windows;
    if (draft) {
        auto& w = windows.emplace_back(*draft);
        if (w.reason.find_first_not_of(" \t\r\n") == w.reason.npos) w.reason = "Pending review";
    }
    appendReviews(windows, d, r);
    if (r.family == "Output") return output(sweep, windows);
    auto g = geometryFor(sweep, c, d);
    if (r.family == "CV") return dielectric(sweep, g, referenceHz, windows);
    if (r.family == "Transfer") return transfer(sweep, g, windows);
    return {};
}
// Cached inputs use the session's file order. Keep the hierarchy lookup and its offset together.
struct Located {
    size_t cohort = 0, substrate = 0, device = 0, offset = 0;
};
bool locate(const Session& session, const Result& r, Located& pos) {
    if (r.source.empty()) return false;
    for (pos.cohort = 0; pos.cohort < session.cohorts.size(); ++pos.cohort) {
        const auto& c = session.cohorts[pos.cohort];
        for (pos.substrate = 0; pos.substrate < c.substrates.size(); ++pos.substrate) {
            const auto& sub = c.substrates[pos.substrate];
            const bool matches = c.name == r.cohort && sub.name == r.substrate;
            for (pos.device = 0; pos.device < sub.devices.size(); ++pos.device) {
                const auto& d = sub.devices[pos.device];
                if (matches && d.name == r.device) return true;
                pos.offset += d.files.size();
            }
        }
    }
    return false;
}
Json extras(const Text& members, Text& error) {
    return parseJson("{" + members + "}", error);
}
} // namespace
bool matchesReview(const Review& review, const Result& r, std::string_view metric, std::string_view branch) {
    auto fit = [](std::string_view key) -> std::string_view {
        if (key == "vt" || key == "lin" || key == "mu_lin" || key == "gm_max" || key == "mu_sat" || key == "K") return "VT";
        if (key == "ss") return "SS";
        if (key == "ro" || key == "VA" || key == "lambda") return "gds";
        if (key == "Ron") return "g_ohmic";
        if (key == "RcW" || key == "Rsh" || key == "LT" || key == "2Rc" || key == "Rc") return "TLM";
        return key;
    };
    return covers(review, r) && review.branch == branch && (metric.empty() || fit(review.metric) == fit(metric));
}
bool Workspace::seedFrom(const Workspace& original, Text& error) {
    auto bytes = writeSession(original.session, error);
    if (!error.empty()) return false;
    auto clone = readSession(bytes, error);
    if (!error.empty()) return false;
    session = std::move(clone);
    base = original.base;
    loadedSession = original.loadedSession;
    fallbackVds = original.fallbackVds;
    referenceHz = original.referenceHz;
    return true;
}
bool Workspace::load(std::span<const Text> paths, Text& error, const Text& excludeDirectory) {
    error.clear();
    if (paths.empty()) return true;
    if (base.empty()) base = parentPath(absolutePath(paths.front(), error));
    if (!error.empty()) return false;
    Text badSession;
    Vector<std::pair<Text, Text>> failedFolders;
    if (paths.size() == 1 && lower(paths.front()).ends_with(".paramex")) {
        auto path = absolutePath(paths.front(), error);
        if (!error.empty()) return false;
        auto bytes = readBytes(path, badSession);
        Session next;
        if (badSession.empty()) next = readSession(bytes, badSession);
        if (badSession.empty()) rebaseSession(next, parentPath(path), base, badSession);
        fallbackVds = missing;
        referenceHz = defaultReferenceHz;
        if (badSession.empty() && !next.extra.empty()) {
            auto object = extras(next.extra, badSession);
            if (const auto* hz = object.find("referenceHz")) {
                if (hz->kind == Json::Number && hz->scalar > 0 && std::isfinite(hz->scalar))
                    referenceHz = hz->scalar;
                else badSession = "Reference frequency must be finite and positive.";
            }
            // Normalize the alias on import so older releases can read the next save.
            if (badSession.empty() && object.find("fallbackVds")) {
                object.take("tlmFallbackVds", badSession);
                for (auto& member : object.children)
                    if (member.name == "fallbackVds") member.name = "tlmFallbackVds";
                const auto json = writeJson(object, badSession);
                if (badSession.empty()) next.extra = json.substr(1, json.size()-2);
            }
            const auto* v = object.find("tlmFallbackVds");
            if (v) {
                if (v->kind == Json::Number && v->scalar != 0) fallbackVds = v->scalar;
                else badSession = "Invalid fallback drain bias.";
            }
        }
        if (!badSession.empty()) {
            next = {};
            addRaw(firstCohort(next), path, base, error).family = "Session";
        }
        session = std::move(next);
        loadedSession = path;
    } else {
        auto& c = firstCohort(session);
        Vector<Text> seen;
        for (auto& co : session.cohorts)
            for (auto& sub : co.substrates)
                for (auto& d : sub.devices)
                    for (auto& file : d.files) seen.push_back(joinPath(base, file.path, error));
        auto add = [&](const Text& path) {
            if (std::any_of(seen.begin(), seen.end(), [&](auto& old) { return samePath(old, path, error); })) return;
            seen.push_back(path);
            addRaw(c, path, base, error);
        };
        for (auto& input : paths) {
            auto path = absolutePath(input, error);
            if (!error.empty()) break;
            Text problem;
            bool found = false;
            if (isDirectory(path, problem))
                for (auto& child : listFiles(path, problem, true, excludeDirectory))
                    if (measurementExtension(child)) {
                        add(child);
                        found = true;
                    }
            if (!found || !problem.empty()) add(path);
            if (!problem.empty()) failedFolders.emplace_back(path, std::move(problem));
        }
    }
    inputs.clear();
    for (auto& c : session.cohorts)
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices)
                for (auto& f : d.files) {
                    auto& input = inputs.emplace_back();
                    if (!badSession.empty()) {
                        input.error = badSession;
                        continue;
                    }
                    input.path = joinPath(base, f.path, input.error);
                    for (auto& [folder, problem] : failedFolders)
                        if (samePath(folder, input.path, input.error)) input.error = problem;
                    auto bytes = readBytes(input.path, input.error);
                    auto hash = sha256(bytes, input.error);
                    if (!input.error.empty()) continue;
                    if (!f.sha256.empty() && f.sha256 != hash) {
                        input.error = "Source SHA-256 differs from saved session";
                        continue;
                    }
                    f.sha256 = std::move(hash);
                    input.sweeps = readMeasurement(input.path, bytes, input.error);
                    for (size_t i = 0; i < input.sweeps.size(); ++i) {
                        const auto& s = input.sweeps[i];
                        if (!s.get(Role::VD) && !s.meta.contains("VDS")) input.missingDrain.push_back(i);
                    }
                    if (input.sweeps.empty() && input.error.empty()) input.error = "No measurement blocks";
                }
    recompute();
    return error.empty();
}
void Workspace::recompute() {
    results.clear();
    size_t offset = 0;
    const Text fallback = std::isfinite(fallbackVds) ? number(fallbackVds) : Text{};
    for (auto& c : session.cohorts) {
        // Measured normalization is valid only after this extraction verifies its sources.
        if (c.geometry.ciSource == "CV") c.geometry.ci = missing;
        Vector<Measurement> electrical;
        Vector<double> cohortCi;
        double linkedCi = missing;
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices) {
                if (d.geometry.ciSource == "CV") d.geometry.ci = missing;
                Vector<double> deviceCi;
                Geometry observed;
                for (auto& file : d.files) {
                    auto addRow = [&]() -> Result& {
                        auto& r = results.emplace_back();
                        r.cohort = c.name;
                        r.substrate = sub.name;
                        r.device = d.name;
                        r.source = file.path;
                        r.family = file.family;
                        return r;
                    };
                    auto& input = inputs[offset++];
                    if (!input.error.empty()) {
                        auto& r = addRow();
                        if (r.family == "TLM")
                            r.lengthUm = std::isfinite(file.lengthUm) ? file.lengthUm :
                                         inheritGeometry(c.geometry, d.geometry).lengthUm;
                        r.analysis.diagnostics.push_back(input.error);
                        continue;
                    }
                    for (auto& sweep : input.sweeps) {
                        observeGeometry(observed, sweep);
                        auto& r = addRow();
                        r.sweep = sweep.name;
                        Text problem;
                        auto family = familyOf(sweep, file, input.path, problem);
                        if (!family) {
                            r.analysis.diagnostics = sweep.diagnostics;
                            r.analysis.diagnostics.push_back(std::move(problem));
                            continue;
                        }
                        r.family = family;
                        if ((r.family == "TLM" || r.family == "Transfer") &&
                            std::binary_search(input.missingDrain.begin(), input.missingDrain.end(),
                                               static_cast<size_t>(&sweep - input.sweeps.data()))) {
                            if (fallback.empty()) sweep.meta.erase("VDS");
                            else {
                                sweep.meta["VDS"] = fallback;
                                r.condition = "Fallback VDS=" + fallback + " V";
                            }
                        }
                        if (r.family == "CV") {
                            r.analysis = fitMeasurement(sweep, r, c, d, referenceHz);
                            for (auto& m : r.analysis.metrics)
                                if (m.key == "Ci" && std::isfinite(m.value)) {
                                    deviceCi.push_back(m.value);
                                    if (r.source == c.geometry.ciPath && r.sweep == c.geometry.ciSweep)
                                        linkedCi = m.value;
                                }
                        } else
                            electrical.push_back({results.size() - 1, &sweep, &d, &input.path, file.lengthUm});
                    }
                }
                useGeometry(d.geometry, observed);
                if (!deviceCi.empty()) {
                    auto average = mean(deviceCi);
                    cohortCi.push_back(average);
                    useMeasuredCi(d.geometry, average);
                }
            }
        // Equal device weighting, independent of the input order or replicate count.
        useMeasuredCi(c.geometry, c.geometry.ciPath.empty() ? mean(cohortCi) : linkedCi);
        for (size_t i = 0; i < electrical.size();) {
            auto substrate = results[electrical[i].row].substrate;
            Vector<TlmInput> lengths;
            Vector<Override> lengthReviews;
            do {
                const auto item = electrical[i++];
                auto& r = results[item.row];
                const auto& s = *item.sweep;
                if (r.family == "TLM") {
                    auto g = geometryFor(s, c, *item.device);
                    r.analysis.diagnostics = s.diagnostics;
                    if (std::isfinite(item.fileLength)) {
                        g.lengthUm = item.fileLength;
                    } else if (!std::isfinite(item.device->geometry.lengthUm) && !s.meta.contains("L_um")) {
                        const double length = channelLengthFromPath(*item.path,true);
                        if (std::isfinite(length)) {
                            g.lengthUm = length;
                            r.analysis.diagnostics.emplace_back("L inferred from path");
                        }
                    }
                    r.lengthUm = g.lengthUm;
                    lengths.push_back({&s, g, r.source});
                    appendReviews(lengthReviews, *item.device, r);
                    auto& count = r.analysis.metrics.emplace_back();
                    count.key = "rows";
                    count.branch = "Input";
                    count.value = static_cast<double>(s.columns.empty() ? 0 : s.columns.front().values.size());
                    auto vg = s.get(Role::VG), vd = s.get(Role::VD), id = s.get(Role::ID);
                    const bool gate = varies(vg) || (!vd && vg);
                    auto axis = gate ? vg : vd;
                    if (id && axis) {
                        auto& trace = r.analysis.curves.emplace_back();
                        trace.key = gate ? "TlmGateId" : "TlmDrainId";
                        trace.branch = "Input";
                        for (size_t k = 0; k < (std::min)(id->size(), axis->size()); ++k)
                            trace.points.push_back({(*axis)[k], std::abs((*id)[k])});
                    }
                } else {
                    if (r.family == "Transfer" && r.condition.empty()) {
                        const double bias = fixedDrain(s);
                        if (std::isfinite(bias)) r.condition = "VDS=" + number(bias) + " V";
                        else if (s.get(Role::VD) || s.meta.contains("VDS")) r.condition = "Invalid VDS";
                    }
                    r.analysis = fitMeasurement(s, r, c, *item.device, referenceHz);
                }
            } while (i < electrical.size() && results[electrical[i].row].substrate == substrate);
            if (!lengths.empty()) {
                auto& group = results.emplace_back();
                group.cohort = c.name;
                group.substrate = std::move(substrate);
                group.device = "Length series";
                group.family = "TLM";
                group.analysis = tlm(lengths, lengthReviews);
            }
        }
    }
    tables = resultTables(results);
}
namespace {
bool setExtraNumber(Text& members, const char* name, double v, Text& error) {
    auto object = extras(members, error);
    object.take(name, error);
    if (std::isfinite(v)) {
        auto& member = object.children.emplace_back(Json::Number);
        member.name = name;
        member.scalar = v;
    }
    auto json = writeJson(object, error);
    if (!error.empty()) return false;
    members = json.substr(1, json.size() - 2);
    return true;
}
}
bool Workspace::globalWL(const Device& d) {
    if (d.geometry.extra.empty()) return false;
    Text error;
    auto obj = extras(d.geometry.extra, error);
    auto key = obj.find("globalWL");
    return key && key->kind == Json::Number && key->scalar == 1;
}
void Workspace::markGlobalWL(Device& d, bool global) {
    if (!global && d.geometry.extra.empty()) return;
    Text error;
    setExtraNumber(d.geometry.extra, "globalWL", global ? 1 : missing, error);
}
bool Workspace::setFallbackVds(double v, Text& error) {
    if (std::isinf(v) || v == 0) {
        error = "Invalid fallback drain bias.";
        return false;
    }
    if (!setExtraNumber(session.extra, "tlmFallbackVds", v, error)) return false;
    fallbackVds = v;
    recompute();
    return true;
}
bool Workspace::setReferenceHz(double hz, Text& error) {
    if (!std::isfinite(hz) || hz <= 0) {
        error = "Reference frequency must be finite and positive.";
        return false;
    }
    if (!setExtraNumber(session.extra, "referenceHz", hz == defaultReferenceHz ? missing : hz, error)) return false;
    referenceHz = hz;
    recompute();
    return true;
}
bool Workspace::setLengthUm(size_t row, double v, Text& error) {
    if (std::isfinite(v) && v > 0 && row < results.size() && results[row].family == "TLM") {
        if (auto* d = device(row))
            for (auto& source : d->files)
                if (source.path == results[row].source) {
                    source.lengthUm = v;
                    recompute();
                    return true;
                }
    }
    error = "Select a TLM source and enter a positive channel length.";
    return false;
}
void Workspace::remove(size_t row, bool wholeDevice) {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return;
    auto& sub = session.cohorts[p.cohort].substrates[p.substrate];
    auto& d = sub.devices[p.device];
    const auto& source = results[row].source;
    for (size_t i = d.files.size(); i-- > 0;) {
        if (!wholeDevice && d.files[i].path != source) continue;
        inputs.erase(inputs.begin() + p.offset + i);
        d.files.erase(d.files.begin() + i);
    }
    if (d.files.empty()) sub.devices.erase(sub.devices.begin() + p.device);
    else d.overrides.erase(std::remove_if(d.overrides.begin(), d.overrides.end(),
        [&](const Review& review) { return review.source == source; }), d.overrides.end());
    recompute();
}
Cohort* Workspace::cohort(size_t row) {
    if (row < results.size())
        for (auto& c : session.cohorts)
            if (c.name == results[row].cohort) return &c;
    return nullptr;
}
Device* Workspace::device(size_t row) {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return nullptr;
    return &session.cohorts[p.cohort].substrates[p.substrate].devices[p.device];
}
bool Workspace::applyCi(size_t row, Text& error) {
    error.clear();
    if (row >= results.size() || results[row].family != "CV" || results[row].analysis.metrics.empty() ||
        !std::isfinite(results[row].analysis.metrics.front().value)) {
        error = "Select a valid capacitance measurement.";
        return false;
    }
    auto& r = results[row];
    auto& g = cohort(row)->geometry;
    g.ciSource = "CV";
    g.ciPath = r.source;
    g.ciSweep = r.sweep;
    recompute();
    return true;
}
bool Workspace::review(size_t row, const Override& w, Text& error) {
    error.clear();
    if (row >= results.size() || w.reason.find_first_not_of(" \t\r\n") == w.reason.npos ||
        !std::isfinite(w.xMin) || !std::isfinite(w.xMax) || w.xMin >= w.xMax) {
        error = "Enter an override reason and ordered finite bounds.";
        return false;
    }
    setReview(row, w, false);
    return true;
}
void Workspace::reset(size_t row, std::string_view metric, std::string_view branch) {
    if (row >= results.size()) return;
    Override w;
    w.metric = metric;
    w.branch = branch;
    setReview(row, w, true);
}
namespace {
bool groupMember(const Result& r, const Result& group) {
    return r.family == "TLM" && !r.source.empty() && r.substrate == group.substrate && r.cohort == group.cohort;
}
}
bool Workspace::hasReview(size_t row, std::string_view metric, std::string_view branch) {
    if (row >= results.size()) return false;
    const auto& selected = results[row];
    auto present = [&](size_t i) {
        const auto* d = device(i);
        return d && std::any_of(d->overrides.begin(), d->overrides.end(), [&](const Review& prior) {
            return matchesReview(prior, results[i], metric, branch);
        });
    };
    if (selected.family == "TLM" && selected.source.empty()) {
        for (size_t i = 0; i < results.size(); ++i)
            if (groupMember(results[i], selected) && present(i)) return true;
        return false;
    }
    return present(row);
}
void Workspace::setReview(size_t row, const Override& w, bool remove) {
    const auto& selected = results[row];
    auto change = [&](size_t i) {
        const auto& r = results[i];
        auto* d = device(i);
        if (!d) return false;
        auto matches = [&](const Review& prior) {
            return matchesReview(prior, r, w.metric, w.branch);
        };
        if (remove && std::none_of(d->overrides.begin(), d->overrides.end(), matches)) return false;
        Vector<Review> updated;
        if (!remove) {
            auto& entry = updated.emplace_back();
            static_cast<Override&>(entry) = w;
            entry.source = r.source;
            entry.sweep = r.sweep;
        }
        for (auto& previous : d->overrides) {
            if (!matches(previous)) {
                updated.push_back(std::move(previous));
                continue;
            }
            // Keep a legacy device-wide override on other matching sweeps.
            if (previous.source.empty() || previous.sweep.empty())
                for (const auto& other : results)
                    if (&other != &r && other.cohort == r.cohort && other.substrate == r.substrate &&
                        other.device == r.device && !other.source.empty() && covers(previous, other)) {
                        auto& copy = updated.emplace_back(previous);
                        copy.source = other.source;
                        copy.sweep = other.sweep;
                    }
        }
        d->overrides = std::move(updated);
        return true;
    };
    bool changed = false;
    if (selected.family == "TLM" && selected.source.empty()) {
        for (size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            if (groupMember(r, selected))
                changed |= change(i);
        }
    } else
        changed = change(row);
    if (!changed) return;
    if (selected.family == "Transfer" || selected.family == "Output") {
        results[row].analysis = refit(row, nullptr);
        tables = resultTables(results);
    } else
        recompute();
}
Analysis Workspace::refit(size_t row, const Override* draft) const {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return {};
    const auto& r = results[row];
    const auto& c = session.cohorts[p.cohort];
    const auto& d = c.substrates[p.substrate].devices[p.device];
    for (auto& f : d.files) {
        const auto& input = inputs[p.offset++];
        if (f.path == r.source)
            for (auto& sweep : input.sweeps)
                if (sweep.name == r.sweep) return fitMeasurement(sweep, r, c, d, referenceHz, draft);
    }
    return {};
}
Metric Workspace::previewFit(size_t row, const Override& draft) const {
    for (auto& m : refit(row, &draft).metrics)
        if (m.branch == draft.branch && m.key == draft.metric) return std::move(m);
    Metric m;
    m.status = "Err";
    m.reason = "Fit unavailable for this sweep and branch.";
    return m;
}
Text Workspace::sessionAt(const Text& directory, Text& error) const {
    bool same = samePath(directory, base, error);
    if (!error.empty()) return {};
    if (same) return writeSession(session, error);
    const Text* roots[] = {&base, &directory};
    return writeSession(
        session, error,
        [](const Text& path, const void* context, Text& why) {
            auto dirs = static_cast<const Text* const*>(context);
            return relativePath(joinPath(*dirs[0], path, why), *dirs[1], why);
        },
        roots);
}
} // namespace px
