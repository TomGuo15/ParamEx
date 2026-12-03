#include "studio_impl.h"
#include "guide_latex.h"
#include "core/version.h"

namespace px {
using namespace ui;
namespace {
constexpr Str topics[]{"Formats", "Columns", "Bias & Geometry", "Auto Gates", "Manual Review"};
constexpr Str formats = "EasyEXPERT CSV, delimited text or Excel (.xlsx).";
constexpr Str details[][5]{
    {formats, "V_{GS} and I_{D}. Include I_{G} for leakage checks. C–f uses frequency and capacitance; C–V uses bias and capacitance.",
     "Supply W, L and C_{ox} for mobility. Measured or fallback V_{DS} sets the regime.",
     "Check overdrive before R². Reject a half-window slope change above 10% in saturation.",
     "Record a reason. Keep the numeric OLS fit with applicable flags: [kink], [leakage-limited], "
     "[R2 < 0.98], [overdrive > |VDS|]."},
    {formats, "V_{DS} and I_{D}. Include V_{GS} as a column or fixed gate bias.",
     "Each gate step has its own fit. Positive and negative drain branches are separate.",
     "Use at least three distinct voltages. The high-field fit starts at 70% of peak |V_{DS}|.",
     "Record a reason when changing a drain-bias window. The numeric OLS fit retains any slope or linearity warning."},
    {formats, "I_{D} and measured or fixed V_{DS}. Optional I_{S} and I_{G} constrain channel current.",
     "Supply W and L per device. L can be inferred from a folder or filename, such as L50 or 50um.",
     "Fit ≥ 3 distinct lengths per gate. Require positive slope and R² ≥ 0.98.",
     "Record a reason for the length window. Rejected slopes and negative contact intercepts retain diagnostics."}
};

Text wrap(DirectWriteMeasurer& measure, Str words, float width, float& height, float fontSize = 12) {
    Text out;
    size_t start = 0;
    unsigned lines = 1;
    for (size_t end = words.find(' '); end != Str::npos; end = words.find(' ', end + 1)) {
        const size_t next = words.find(' ', end + 1);
        if (measure.advance(words.substr(start, next - start), fontSize) <= width) continue;
        out += words.substr(start, end - start);
        out += '\n';
        start = end + 1;
        ++lines;
    }
    out += words.substr(start);
    height = lines * (fontSize * 1.3f) + 4;
    return out;
}
} // namespace

void Studio::Impl::drawEquation(Painter& painter, const Item& item) {
    const auto& row = latex::rows[item.flags];
    const R box = item.r;
    const float scale = std::min({1.65f / latex::units, box.w / row.w, box.h / row.h});
    if (scale <= 0) return;
    const float x = box.x + (box.w - row.w * scale) / 2;
    const float y = box.y + (box.h - row.h * scale) / 2;
    painter.glyphs(x, y, scale, item.color, latex::paths, latex::offsets,
                   std::span(latex::placements).subspan(row.firstGlyph, row.glyphCount));
    for (auto rule : std::span(latex::rules).subspan(row.firstRule, row.ruleCount))
        painter.fill(x + rule.x * scale, y + rule.y * scale, rule.w * scale, rule.h * scale, item.color);
}

void Studio::Impl::guide() {
    targets.clear(); // Only controls on the modal guide can receive input.
    add(Mark::fill, {0, 0, width, height}, 0x73000f30);
    const float w = std::min(880.f, width - 64), h = std::min(576.f, height - 56);
    guideBox = {(width - w) / 2, (height - h) / 2, w, h};
    const auto r = guideBox;
    const float left = r.x + 24, right = r.x + w - 24;
    plate(r, white, edge, 10);
    const float titleWidth = measure.advance("Technical Guide", 19, true);
    label({left, r.y + 13, titleWidth, 31}, "Technical Guide", {19, primary, true});
    label({left + titleWidth + 10, r.y + 19, 95, 19}, Text("v").append(appVersion), {12, muted});
    constexpr Str pages[]{"Transfer", "Output", "TLM"};
    R tabs{r.x + (w - 222) / 2, r.y + 12, 222, 30};
    plate(tabs, mat, edge, 7);
    for (unsigned i = 0; i < std::size(pages); ++i)
        segment({tabs.x + 3 + i * 72, tabs.y + 3, 72, 24}, pages[i], Act::guideTab, i, s.guideTab == i);
    const R close = guideClose();
    constexpr const char* statuses[]{"Check for updates", "Checking…", "Up to date", "Check failed · Retry",
                                     "Folder is read-only · Retry"};
    const auto title = s.updateVersion.empty()
        ? Text(statuses[static_cast<size_t>(s.updateState)]) : "Restart to v" + s.updateVersion;
    const auto update = !s.updateVersion.empty() ? Act::restartUpdate
                      : s.updateState == UpdateView::checking ? Act::none : Act::checkUpdate;
    const auto display = middle(measure, title, close.x - tabs.x - tabs.w - 32, 11.5f, true);
    const float linkWidth = measure.advance(display, 11.5f, true) + 12;
    link({close.x - linkWidth - 8, close.y, linkWidth, close.h}, display, update);
    if (close.contains(pointerX, pointerY)) plate(close, raised, edge, 5);
    add(Mark::close, close, colors[muted]);
    line(left, r.y + 54, right, r.y + 54, edge);

    constexpr float keyWidth = 93, leftWidth = 264, gutter = 20;
    const size_t page = s.guideTab;
    const float col = left + leftWidth + gutter, valueWidth = leftWidth - keyWidth;
    Text paragraphs[std::size(topics)];
    float rowHeights[std::size(topics)]{};
    float leftHeight = 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        paragraphs[i] = wrap(measure, details[page][i], valueWidth, rowHeights[i]);
        leftHeight += rowHeights[i] + 12;
    }
    const R body{left, r.y + 65, right - left, h - 122};
    const float cardHeight = page == 0 ? 442.f : page == 1 ? 290.f : 315.f;
    guideScrollMax = std::max(0.f, std::max(cardHeight, leftHeight) - body.h);
    guideScroll = std::clamp(guideScroll, 0.f, guideScrollMax);
    add(Mark::clip, body);
    const float top = body.y - guideScroll;
    label({left, top, leftWidth, 22}, "Input & Quality Gates", {15, primary, true});
    label({col, top, right - col, 22}, "Extraction Equations", {15, primary, true});
    float y = top + 32;
    for (size_t i = 0; i < std::size(topics); ++i) {
        label({left, y, keyWidth - 4, 20}, topics[i], {11.5f, shade, true});
        label({left + keyWidth, y, valueWidth, rowHeights[i]}, paragraphs[i], 12);
        y += rowHeights[i] + 12;
        if (i + 1 < std::size(topics)) line(left, y - 7, left + leftWidth, y - 7, grid);
    }

    const float x = col + 14;
    auto card = [&](float offset, float cardH, Str title, Str note, int firstRow, int rows) {
        const R frame{col, top + offset, right - col, cardH};
        const float inner = frame.w - 28;
        add(Mark::fill, frame, 0xf4f8fb, 7);
        border(frame, edge, 7);
        label({x, frame.y + 6, inner, 21}, title, {13, shade, true});
        float captionHeight;
        const Text caption = wrap(measure, note, inner, captionHeight, 11.5f);
        const float captionY = frame.y + cardH - captionHeight - 4;
        label({x, captionY, inner, captionHeight}, caption, {11.5f, muted});
        const float equationsY = frame.y + 26;
        const float rowHeight = (captionY - 3 - equationsY) / rows;
        for (int i = 0; i < rows; ++i)
            add(Mark::equation, {x, equationsY + i * rowHeight + 2, inner, rowHeight - 4},
                colors[primary], 0, firstRow + i);
    };
    if (page == 0) {
        card(30, 152, "Threshold & Mobility (Sat / Lin)",
             "The linear fit uses g_{m} = |m|. Subtract the bias term for n-channel devices and add it for p-channel.", 0, 2);
        card(190, 137, "Subthreshold Swing & Hysteresis",
             "Compare reverse and forward gate voltages at matched log currents in their shared range.", 2, 2);
        card(335, 107, "Gate Capacitance (C–f / C–V / Stack)",
             "Use quasi-static C–f capacitance at f_{ref} (or C–V plateau) per pad area, or dielectric permittivity and thickness.", 4, 1);
    } else if (page == 1) {
        card(30, 112, "Low-Field Ohmic Conductance",
             "Use the first 30% of the drain-bias magnitude range, up to 0.2 V.", 5, 1);
        card(152, 126, "High-Field Saturation & Early Voltage",
             "The high-field slope sets output resistance. At zero slope the Early voltage is unresolved.", 6, 1);
    } else {
        card(30, 151, "Width-Normalized Length Fit",
             "L is in µm and R_{tot}·W is in Ω·cm. The intercept b includes both contacts.", 7, 2);
        card(191, 114, "Contact-Free Intrinsic Mobility",
             "Adjacent gate steps need a common positive C_{ox} and valid sheet resistance.", 9, 1);
    }
    add(Mark::endClip, {});
    if (guideScrollMax > 0) {
        const float thumb = body.h * body.h / (body.h + guideScrollMax);
        box({right + 9, body.y + guideScroll / guideScrollMax * (body.h - thumb), 3, thumb}, edge, 1.5f);
    }

    constexpr Str keys[]{"1–3", "J / K", "F / B", "Ctrl+O", "Ctrl+S", "Ctrl+E", "Enter / Esc"};
    constexpr Str actions[]{"Modes", "Device", "Branch", "Open", "Save", "Export", "Commit / Cancel"};
    R strip{left, r.y + h - 48, w - 48, 36};
    plate(strip, white, edge, 7);
    float used = 0;
    for (size_t i = 0; i < std::size(keys); ++i)
        used += measure.advance(keys[i], 11, true) + 18 + measure.advance(actions[i], 11.5f);
    const float gap = (strip.w - used) / (std::size(keys) + 1);
    float pen = left + gap;
    for (size_t i = 0; i < std::size(keys); ++i) {
        const float keyW = measure.advance(keys[i], 11, true) + 12;
        R chip{pen, strip.y + 7, keyW, 22};
        add(Mark::fill, chip, 0xf4f8fb, 4);
        border(chip, edge, 4);
        label({pen, chip.y + 3, keyW, 16}, keys[i], {11, primary, true, 1});
        pen += keyW + 6;
        const float actionW = measure.advance(actions[i], 11.5f);
        label({pen, chip.y + 3, actionW + 1, 18}, actions[i], {11.5f, muted});
        pen += actionW + gap;
    }
}
} // namespace px
