#include "extract.h"
#include "ui/workspace.h"
#include "platform/files.h"
#include <cstdio>

namespace px {
int extract(std::span<const Text> inputs, const Text& outputDir, Text& error) {
    error.clear();
    if (inputs.empty() || outputDir.empty()) {
        error = "Extraction needs inputs and an output directory";
        return 1;
    }
    Workspace workspace;
    workspace.base = absolutePath(outputDir, error);
    if (!error.empty() || !workspace.load(inputs, error, workspace.base)) return 1;
    bool failed = workspace.results.empty();
    for (auto& r : workspace.results) {
        if (r.analysis.metrics.empty() || !r.analysis.diagnostics.empty()) failed = true;
        for (auto& m : r.analysis.metrics)
            if (m.status == "Err") failed = true;
    }
    if (!workspace.bundle(workspace.base, error)) return 1;
    std::printf("Published %zu measurement and group records to %s\n", workspace.results.size(),
                workspace.base.c_str());
    if (failed) std::fputs("See Results.csv and Diagnostics.csv for failed inputs or fits.\n", stderr);
    return failed ? 2 : 0;
}
} // namespace px
