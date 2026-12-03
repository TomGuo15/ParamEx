#pragma once
#include "core/types.h"
#include <memory>

struct IDWriteTextLayout;
namespace px {
struct MeasuredText {
    IDWriteTextLayout* layout;
    float advance, baseline; // DIPs
};
// Split the Studio's inline math notation into baseline, subscript and superscript runs.
template<class F> void textRuns(std::string_view line, F run) {
    size_t start = 0;
    for (size_t at = 0; at + 1 < line.size(); ++at) {
        if ((line[at] != '_' && line[at] != '^') || line[at + 1] != '{') continue;
        auto close = line.find('}', at + 2);
        if (close == line.npos) continue;
        if (at > start) run(line.substr(start, at - start), 0);
        run(line.substr(at + 2, close - at - 2), line[at]);
        at = close;
        start = close + 1;
    }
    if (start < line.size()) run(line.substr(start), 0);
}
class DirectWriteMeasurer {
public:
    DirectWriteMeasurer();
    ~DirectWriteMeasurer();
    void reset();
    MeasuredText layout(std::string_view text, float sizeDip, bool bold);
    float advance(std::string_view line, float sizeDip, bool bold = false);
    Text error;
private:
    struct Fonts;
    std::unique_ptr<Fonts> fonts;
};
}
