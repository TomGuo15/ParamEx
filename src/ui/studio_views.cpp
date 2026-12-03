#include "studio_impl.h"

namespace px {
using namespace ui;

void Studio::Impl::header(Workspace& w) {
    box(s.layout.bar, primary);
    R logo{14, 10, 28, 28};
    add(Mark::fill, logo, 0x1e293b, 6.2f);
    add(Mark::stroke, logo, 0x24ffffff, 6.2f);
    add(Mark::tft, logo);
    label({50, 14, 58, 23}, "ParamEx", {14, white, true});
    R session{114, 13, 126, 22};
    add(Mark::fill, session, 0x10ffffff, 5);
    auto sessionLabel = insetRect(session, {5, 2, 5, 1});
    add(Mark::text, sessionLabel, 0xc0ffffff, 11.5f, 0,
        middle(measure, s.sessionName.empty() ? Str("Unsaved") : Str(s.sessionName), sessionLabel.w, 11.5f, false));
    constexpr Str names[] = {"Transfer", "Output", "TLM"};
    size_t counts[3]{};
    for (auto& r : w.results) {
        if (r.family == "Transfer") ++counts[0];
        if (r.family == "Output") ++counts[1];
        if (r.family == "TLM" && r.source.empty()) ++counts[2];
    }
    constexpr float tabWidth = 84, pillWidth = tabWidth * std::size(names);
    float start = (width - pillWidth) / 2;
    R track{start - 3, 8, pillWidth + 6, 32};
    add(Mark::fill, track, 0x6c000000, 8);
    add(Mark::stroke, track, 0x18ffffff, 8);
    for (unsigned i = 0; i < std::size(names); ++i) {
        R r{start + i * tabWidth, 11, tabWidth, 26};
        bool active = s.mode == i;
        if (active)
            box(r, white, 5);
        else if (r.contains(pointerX, pointerY))
            add(Mark::fill, r, 0x1affffff, 5);
        auto count = std::to_string(counts[i]);
        float nameW = measure.advance(names[i], 12, true), countW = measure.advance(count, 10);
        float nameX = r.x + (r.w - nameW - 4 - countW) / 2;
        add(Mark::text, {nameX, r.y + 4, nameW, 20}, active ? colors[primary] : 0xbeffffff, 12, 1, names[i]);
        add(Mark::text, {nameX + nameW + 4, r.y + 5, countW, 18}, active ? colors[muted] : 0x94ffffff, 10, 0, count);
        hit(r, Act::workspace, i);
    }
    R help{width - 38, 12, 24, 24};
    constexpr float openWidth = 66, saveWidth = 48, exportWidth = 74, gap = 6;
    float bx = help.x - openWidth - saveWidth - exportWidth - 3 * gap;
    if (!s.updateVersion.empty()) {
        const float space = bx - track.x - track.w - 2 * gap;
        const auto title = middle(measure, "Restart · v" + s.updateVersion, space - 16, 12, true);
        const float pill = measure.advance(title, 12, true) + 16;
        button({bx - gap - pill, 10, pill, 28}, title, Act::restartUpdate, 0, true);
    }
    for (auto act : {Act::open, Act::save, Act::exports}) {
        bool exp = act == Act::exports, hasMenu = act != Act::save;
        bool enabled = act == Act::open || !w.results.empty();
        R r{bx, 10, exp ? exportWidth : hasMenu ? openWidth : saveWidth, 28};
        add(Mark::fill, r, exp && enabled ? colors[accent] : 0x10ffffff, 6);
        add(Mark::stroke, r, 0x1affffff, 6);
        Color ink = enabled ? colors[white] : 0x55ffffff;
        add(Mark::text, {r.x, r.y + 5, r.w - (hasMenu ? 14 : 0), 22}, ink, 12, 5,
            exp ? "Export" : hasMenu ? "Open" : "Save");
        if (hasMenu) add(Mark::downChevron, itemRect(r, {7, 0, 14, 28}, true), ink);
        if (enabled) hit(r, act);
        if (menu == act) menuBox = r;
        bx += r.w + gap;
    }
    add(Mark::stroke, help, help.contains(pointerX, pointerY) ? 0xebffffff : 0xa5ffffff, 12);
    label({help.x, help.y + 1, 24, 21}, "?", {14, white, true, 1});
    hit(help, Act::guide);
}
void Studio::Impl::selectDevice(Workspace& w, size_t row) {
    if (!s.tlm && row < w.results.size()) {
        Str family = s.mode == 1 ? "Output" : "Transfer";
        if (w.results[row].family != family)
            for (size_t i = 0; i < w.results.size(); ++i)
                if (w.results[i].family == family && sameDevice(w.results[row], w.results[i])) {
                    row = i;
                    break;
                }
    }
    select(row);
}
void Studio::Impl::setTab(Workspace& w, size_t index) {
    if (s.mode == index) {
        if (index == 0 && s.selected < w.results.size() && w.results[s.selected].family != "Transfer")
            selectDevice(w, s.selected);
        return;
    }
    s.mode = index;
    change();
    tableScroll = 0;
    s.tlm = index == 2;
    lists(w);
    if (s.tlm) return;
    selectDevice(w, s.selected);
    const Str family = index == 1 ? "Output" : "Transfer";
    if (s.selected < w.results.size() && w.results[s.selected].family != family)
        for (size_t i = 0; i < w.results.size(); ++i)
            if (w.results[i].family == family) {
                select(i);
                s.message.clear();
                break;
            }
}
StudioAction Studio::Impl::activate(Workspace& w, const Target& t) {
    dirty = true;
    switch (t.act) {
    case Act::files:
        return StudioAction::loadFiles;
    case Act::save:
        return StudioAction::save;
    case Act::checkUpdate:
        return StudioAction::checkUpdate;
    case Act::restartUpdate:
        return StudioAction::restartUpdate;
    case Act::guide:
        s.guideTab = s.mode;
        guideScroll = 0;
        s.guideOpen = true;
        break;
    case Act::guideTab:
        s.guideTab = t.index;
        guideScroll = 0;
        break;
    case Act::workspace:
        setTab(w, t.index);
        break;
    case Act::sweep:
        sweep = t.index != 0;
        tableScroll = 0;
        break;
    case Act::branch:
        both = t.index == branches.size();
        if (!both) branchIndex = t.index;
        break;
    case Act::gate:
        if (!branches.empty()) gate = (gate + 1) % branches.size();
        break;
    case Act::gateStep:
        if (t.index < branches.size()) gate = t.index;
        break;
    case Act::open:
    case Act::exports:
        menu = menu == t.act ? Act::none : t.act;
        break;
    case Act::choice: {
        constexpr StudioAction actions[]{StudioAction::bundle, StudioAction::xlsx, StudioAction::csv};
        bool opening = menu == Act::open;
        menu = Act::none;
        if (opening) return t.index == 0 ? StudioAction::loadFiles : StudioAction::loadFolder;
        return actions[t.index];
    }
    case Act::reset:
        if (!s.readOnly) {
            if (s.tlm && gate < branches.size()) {
                w.reset(s.selected, {}, branches[gate]);
            } else
                for (auto& b : bands) w.reset(s.selected, b.metric, b.branch);
            touch();
        }
        break;
    case Act::reason:
        if (!s.readOnly && t.index < bands.size()) {
            auto& b = bands[t.index];
            const auto& result = w.results[s.selected];
            draft = {b.metric, b.branch, b.left, b.right, {}};
            if (auto* d = w.device(s.selected))
                for (const auto& review : d->overrides)
                    if (matchesReview(review, result, b.metric, b.branch)) {
                        draft.reason = review.reason;
                        break;
                    }
            preview = w.previewFit(s.selected, draft);
            previewLabel = quality(preview.r2);
            setField(Field::reason, reason, draft.reason);
            return StudioAction::edit;
        }
        break;
    case Act::bound:
        if (!s.readOnly && t.index / 2 < bands.size()) {
            boundIndex = t.index / 2;
            auto& b = bands[boundIndex];
            setField(t.index % 2 ? Field::upper : Field::lower, t.r, number(t.index % 2 ? b.right : b.left));
            return StudioAction::edit;
        }
        break;
    default:
        return dataAction(w, t);
    }
    return StudioAction::none;
}
bool Studio::commit(Workspace& w, Str value, Text& error) {
    auto& u = *impl;
    error.clear();
    if (u.field == Field::none) return true;
    if (readOnly) {
        error = "Wait for the current operation.";
        return false;
    }
    Text numeric;
    if (u.field != Field::reason && value.find("−") != Str::npos) {
        size_t at;
        while ((at = value.find("−")) != Str::npos) {
            numeric.append(value.substr(0, at)).append("-");
            value.remove_prefix(at + Str("−").size());
        }
        numeric.append(value);
        value = numeric;
    }
    if (u.field == Field::upper || u.field == Field::lower) {
        if (u.boundIndex >= u.bands.size()) {
            error = "Fit window unavailable.";
            return false;
        }
        auto& b = u.bands[u.boundIndex];
        bool high = u.field == Field::upper;
        double v = missing;
        if (parseNumber(value, v)) {
            if (v == (high ? b.right : b.left)) {
                u.field = Field::none;
                u.touch();
                return true;
            }
            if (b.logFrequency && b.left == b.right) high = v > b.left;
        }
        if (!std::isfinite(v) || b.samples.empty() || v < b.samples.front() || v > b.samples.back() ||
            (high ? v <= b.left : v >= b.right)) {
            error = "Enter ordered bounds within the measured range.";
            return false;
        }
        u.draft = {b.metric, b.branch, high ? b.left : v, high ? v : b.right, {}};
        u.preview = w.previewFit(selected, u.draft);
        u.previewLabel = quality(u.preview.r2);
        u.setField(Field::reason, u.reason, {});
        u.dirty = true;
        return true;
    }
    if (u.field == Field::reason) {
        u.draft.reason = value;
        if (!w.review(selected, u.draft, error)) return false;
    } else if (!u.commitData(w, value, error))
        return false;
    u.field = Field::none;
    u.touch();
    return true;
}
} // namespace px
