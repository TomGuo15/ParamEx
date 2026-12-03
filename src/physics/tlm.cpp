#include "detail.h"
#include "../io/measurement.h"
#include <map>

namespace px {
using namespace detail;
namespace {

using Gate = std::pair<bool,double>; // false = ungated.
struct DeviceResistance { double length, width, resistance, ci; };
struct Sheet { double gate, rsh, ci; Text label; };

void collect(const TlmInput& input, std::map<Gate,Vector<DeviceResistance>>& groups, Vector<double>& steps,
             double leakageFactor, Analysis& a) {
    const auto* s = input.sweep;
    const Text& name = input.source;
    if (!s) { a.diagnostics.push_back(name + ": no TLM sweep."); return; }
    for (const auto& d : s->diagnostics) a.diagnostics.push_back(name + ": " + d);
    const auto& g = input.geometry;
    double length = g.lengthUm, width = g.widthUm;
    if (!std::isfinite(length)) length = parameter(*s,"L_um");
    if (!std::isfinite(length)) {
        length = channelLengthFromPath(name,true);
        if (!std::isfinite(length)) length = channelLengthFromPath(s->name);
        if (std::isfinite(length)) a.diagnostics.push_back(name + ": L inferred from path");
    }
    if (!std::isfinite(width)) width = parameter(*s,"W_um");
    auto *id = s->get(Role::ID), *is = s->get(Role::IS), *ig = s->get(Role::IG);
    auto *vd = s->get(Role::VD), *vg = s->get(Role::VG);
    if (!positive(length) || !positive(width) || !id || id->empty()) {
        a.diagnostics.push_back(name + ": TLM requires positive L, W and measured ID."); return;
    }
    const double fixedVd = parameter(*s,"VDS"), fixedVg = parameter(*s,"VGS");
    std::map<Gate,Vector<Point>> data;
    size_t dropped = 0;
    for (size_t i = 0; i < id->size(); ++i) {
        const double gate = vg ? cell(vg,i) : fixedVg;
        const bool gated = vg || std::isfinite(fixedVg);
        if (gated && !std::isfinite(gate)) { ++dropped; continue; }
        auto& points = data[{gated,gated ? gateStep(steps,gate) : 0}];
        const double v = std::abs(vd ? cell(vd,i) : fixedVd);
        double current = std::abs(cell(id,i));
        if (is) {
            const double source = std::abs(cell(is,i));
            current = std::isfinite(source) && std::isfinite(current) ? (std::min)(source,current) : noMetric;
        }
        if (!std::isfinite(v) || !std::isfinite(current) ||
            (ig && !(positive(leakageFactor) && current >= leakageFactor*std::abs(cell(ig,i))))) {
            ++dropped; continue;
        }
        if (positive(v) && positive(current)) points.push_back({v,current});
        else if (v != 0 || current != 0) ++dropped;
    }
    if (dropped) a.diagnostics.push_back(name + ": " + std::to_string(dropped) + " invalid or leakage-limited TLM row(s).");
    for (auto& [gate,points] : data) {
        auto& group = groups[gate];
        if (points.empty()) { a.diagnostics.push_back(name + ": no usable drain-bias samples."); continue; }
        const double bias = points.front().x;
        const bool swept = std::any_of(points.begin(),points.end(),[&](Point p){
            return std::abs(p.x-bias) > drainTolerance(bias);
        });
        // Fixed-bias samples give V/I directly. For an I-V sweep use the low-bias conductance.
        if (swept) points.erase(std::remove_if(points.begin(),points.end(),[](Point p){ return p.x > .2; }),points.end());
        if (points.empty()) { a.diagnostics.push_back(name + ": no low-bias TLM interval at |VD| <= 0.2 V."); continue; }
        double conductance;
        if (!swept) {
            Vector<double> readings;
            for (auto p : points) readings.push_back(p.y/p.x);
            conductance = quantile(std::move(readings),.5);
        } else {
            auto fit = regress(points,true);
            if (!(fit.r2 >= .98)) { a.diagnostics.push_back(name + ": weak low-bias TLM conductance fit."); continue; }
            conductance = fit.slope;
        }
        if (positive(conductance)) group.push_back({length,width,1/conductance,resolvedCi(g)});
        else a.diagnostics.push_back(name + ": unresolved TLM conductance.");
    }
}
} // namespace

Analysis tlm(std::span<const TlmInput> inputs, std::span<const Override> windows, double leakageFactor) {
    Analysis a;
    std::map<Gate,Vector<DeviceResistance>> groups;
    Vector<double> steps;
    for (const auto& in : inputs) collect(in,groups,steps,leakageFactor,a);
    if (groups.empty()) a.metrics.push_back(metric("RcW","TLM",noMetric,"No usable length series."));
    Vector<Sheet> sheets;
    Curve contacts{"RcW","TLM",{}};
    for (auto& [gate,devices] : groups) {
        Text label = gate.first ? gateLabel(gate.second) : "Ohmic";
        const auto* w = window(windows,label,{"TLM","RcW","Rsh","LT","2Rc","Rc"});
        std::map<double,Vector<double>> byLength;
        double width = noMetric, ci = noMetric;
        bool first = true;
        for (auto& d : devices) {
            byLength[d.length].push_back(d.resistance*d.width*1e-4);
            if (w && (d.length < w->xMin || d.length > w->xMax)) continue;
            if (first) { width = d.width; ci = d.ci; first = false; }
            if (d.width != width) width = noMetric;
            if (d.ci != ci) ci = noMetric;
        }
        Curve curve{"RtotW",label,{}};
        Vector<Point> selected;
        for (auto& [length,rw] : byLength) {
            Point p{length,mean(rw)};
            curve.points.push_back(p);
            if (!w || (validWindow(*w) && p.x >= w->xMin && p.x <= w->xMax)) selected.push_back(p);
        }
        a.curves.push_back(std::move(curve));
        Metric sheet = metric("Rsh",label,noMetric,"TLM needs at least three distinct channel lengths.");
        if (selected.size() >= 3) {
            auto fit = regress(selected);
            if (positive(fit.slope) && fit.r2 >= .98) {
                sheet.value = fit.slope * 1e4;
                setFit(sheet,fit,selected,w);
            } else sheet.reason = "Rejected TLM slope or R2 below 0.98.";
        }
        if (!std::isfinite(sheet.value)) failedReview(sheet,w);
        a.metrics.push_back(sheet);
        const bool negative = sheet.intercept < 0;
        const char* widthError = negative ? "Negative contact intercept." : "Common contact width required.";
        double rcw = negative ? noMetric : sheet.intercept/2, rc = rcw/(width*1e-4);
        addDerived(a,sheet,"RcW",rcw,"Negative contact intercept.");
        addDerived(a,sheet,"2Rc",2*rc,widthError);
        addDerived(a,sheet,"Rc",rc,widthError);
        addDerived(a,sheet,"LT",rcw/sheet.value*1e4,"Negative contact intercept.");
        if (gate.first) {
            sheets.push_back({gate.second,sheet.value,ci,label});
            contacts.points.push_back({gate.second,rcw});
        }
    }
    if (!contacts.points.empty()) a.curves.push_back(std::move(contacts));
    Curve mobility{"mu0","TLM",{}};
    for (size_t i = 0; i < sheets.size(); ++i) {
        const auto& here = sheets[i];
        const auto& left = sheets[i == 0 ? 0 : i-1];
        const auto& right = sheets[(std::min)(i+1,sheets.size()-1)];
        double mu = noMetric;
        if (positive(here.rsh) && positive(left.rsh) && positive(right.rsh) && positive(here.ci) &&
            left.ci == here.ci && right.ci == here.ci && right.gate > left.gate) {
            mu = std::abs((1/right.rsh-1/left.rsh)/(right.gate-left.gate))/(here.ci*1e-9);
        }
        a.metrics.push_back(metric("mu0",here.label,mu,std::isfinite(mu) ? "" :
            "Adjacent gated sheet-conductance fits and a shared positive Ci are required."));
        mobility.points.push_back({here.gate,mu});
    }
    if (!mobility.points.empty()) a.curves.push_back(std::move(mobility));
    return a;
}
} // namespace px
