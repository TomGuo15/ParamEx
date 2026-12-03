#include "test.h"
#include "../src/physics/analysis.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
using namespace px;
bool near(double a, double b, double rel = 1e-8) {
    return std::abs(a-b) <= rel * (std::max)(std::abs(b),1e-12);
}
const Metric& result(const Analysis& a, std::string_view key, std::string_view branch = {}) {
    for (const auto& m : a.metrics) if (m.key == key && (branch.empty() || branch == m.branch)) return m;
    testFailure(("Missing synthetic metric " + px::Text(key)).c_str());
}
bool has(const Analysis& a, std::string_view key) {
    for (const auto& m : a.metrics) if (m.key == key && std::isfinite(m.value)) return true;
    return false;
}
Geometry geom() {
    Geometry g;
    g.widthUm = 100; g.lengthUm = 10; g.ci = 10; g.areaCm2 = 1e-4;
    return g;
}

// Square-law on state, exponential off state, and signed p-channel drain current.
Sweep saturation(bool both) {
    Sweep s;
    s.meta["VDS"] = "-20";
    s.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}},{Role::IG,"IG",{}}};
    auto row = [&](double v, double shift) {
        double t = -v - shift;
        double current = t < 1 ? 1e-7 * std::pow(10.,t-1) : 1e-7*t*t;
        s.columns[0].values.push_back(v);
        s.columns[1].values.push_back(-current);
        s.columns[2].values.push_back(1e-12);
    };
    for (int i = -12; i <= 20; ++i) row(-.5*i,0);
    if (both) for (int i = 20; i >= -12; --i) row(-.5*i,.5);
    return s;
}

void transferTests() {
    auto s = saturation(true);
    auto a = transfer(s,geom());
    const auto& vt = result(a,"VT","Forward");
    CHECK(std::abs(vt.value) < 1e-9 && near(vt.r2,1));
    CHECK(near(result(a,"K","Forward").value,1e-7));
    CHECK(near(result(a,"mu_sat","Forward").value,2));
    auto noisyDrain = s;
    auto& vd = noisyDrain.columns.emplace_back(Column{Role::VD,"VD",{}});
    vd.values = Vector<double>(s.columns[0].values.size(),-20);
    vd.values.front() = -20.015;
    vd.values.back() = -19.985;
    CHECK(fixedDrain(noisyDrain) == -20 && has(transfer(noisyDrain,geom()),"mu_sat"));
    vd.values.back() = -19.97;
    CHECK(!has(transfer(noisyDrain,geom()),"VT"));
    vd.values.back() = missing;
    CHECK(!std::isfinite(fixedDrain(noisyDrain)));
    CHECK(!has(a,"mu_lin"));
    CHECK(near(result(a,"SS","Forward").value,1000));
    CHECK(result(a,"SS","Forward").xMax <= 3.5);
    CHECK(near(result(a,"DeltaVT").value,-.5,1e-5));
    CHECK(result(a,"direction","Forward").value == -1 && result(a,"direction","Reverse").value == 1);
    auto masked = s;
    std::fill(masked.columns[2].values.begin(),masked.columns[2].values.end(),1.);
    CHECK(!has(transfer(masked,geom()),"SS"));
    CHECK(!has(transfer(s,geom(),{},1e15),"SS"));
    s.columns.pop_back();
    CHECK(has(transfer(s,geom()),"SS"));
    const Override review{"SS","Forward",0,2.5,"Observed stable log slope"};
    a = transfer(s,geom(),{&review,1});
    auto reviewed = result(a,"SS","Forward");
    CHECK(reviewed.status == "Reviewed" && reviewed.reason == review.reason && reviewed.n == 6);
    auto invalid = review;
    invalid.reason = " ";
    CHECK(!std::isfinite(result(transfer(s,geom(),{&invalid,1}),"SS","Forward").value));
    // Automatic selection avoids the kink; a reviewed interval uses all its samples.
    auto kink = saturation(false);
    for (size_t i = 0; i < kink.columns[0].values.size(); ++i) {
        double t = -kink.columns[0].values[i];
        if (t > 7) kink.columns[1].values[i] = -1e-7 * std::pow(7+2*(t-7),2);
    }
    const Override kinkWindow{"VT","Forward",-10,-4,"Inspect slope break"};
    auto automatic = result(transfer(kink,geom()),"VT");
    CHECK(automatic.status == "Auto" && (automatic.xMin >= -7 || automatic.xMax <= -7));
    auto kinkFit = transfer(kink,geom(),{&kinkWindow,1});
    auto vtKink = result(kinkFit,"VT");
    CHECK(vtKink.status == "Reviewed" && vtKink.reason.find("kink") != Text::npos && vtKink.n == 13);
    CHECK(near(vtKink.value, -7 + (7 + 10.5/13)/1.5, 2e-9));
    CHECK(near(result(kinkFit,"mu_sat").value, 2*1.5*1.5, 2e-9));
    CHECK(result(kinkFit,"mu_sat").reason == vtKink.reason);
    // A small drain bias can still saturate the measured overdrive.
    Sweep smallBias;
    smallBias.meta["VDS"] = "0.8";
    smallBias.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}}};
    for (int i = -25; i <= 75; i += 5) {
        double v = i / 100.;
        smallBias.columns[0].values.push_back(v);
        smallBias.columns[1].values.push_back(v > 0 ? 1e-7*v*v : 1e-12);
    }
    CHECK(has(transfer(smallBias,geom()),"mu_sat"));
    for (auto key : {"VT", "mu_sat"}) {
        const Override smallWindow{key,"Forward",.25,.75,"Review saturation at small drain bias"};
        auto reviewedSmall = transfer(smallBias,geom(),{&smallWindow,1});
        auto& mobility = result(reviewedSmall,"mu_sat");
        CHECK(near(mobility.value,2) && mobility.status == "Reviewed" && mobility.reason == smallWindow.reason);
        CHECK(!has(reviewedSmall,"mu_lin"));
    }
    Sweep lin;
    lin.meta["VDS"] = "0.1";
    lin.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}}};
    for (int i = 0; i <= 40; ++i) {
        const double v = .25*i;
        lin.columns[0].values.push_back(v);
        lin.columns[1].values.push_back(v >= 2.25 ? 2e-6*(v-2.05) : 1e-10);
    }
    a = transfer(lin,geom());
    CHECK(near(result(a,"VT").value,2));
    CHECK(near(result(a,"gm_max").value,2e-6));
    CHECK(near(result(a,"mu_lin").value,200));
    CHECK(!has(a,"mu_sat"));
    for (auto invalidBias : {"0", "unknown"}) {
        s.meta["VDS"] = invalidBias;
        a = transfer(s,geom());
        CHECK(!has(a,"VT") && has(a,"SS"));
        noisyDrain.columns.back().values.back() = -20;
        noisyDrain.meta["VDS"] = invalidBias;
        CHECK(!has(transfer(noisyDrain,geom()),"VT"));
    }
    s.meta.clear();
    a = transfer(s,geom());
    CHECK(std::abs(result(a,"VT").value) < 1e-9 && near(result(a,"mu_sat").value,2,2e-9));
    CHECK(has(a,"SS") && has(a,"DeltaVT") && has(a,"Von"));
    s.meta["VDS"] = "2";
    a = transfer(s,geom());
    CHECK(result(a,"mu_sat").status == "Warn" && result(a,"VT").reason.find("quasi-saturation") != Text::npos);
    auto manualSS = transfer(masked,geom(),{&review,1});
    CHECK(result(manualSS,"SS").reason.find("leakage-limited") != Text::npos && near(result(manualSS,"SS").value,1000));
    lin.columns[1].values[0] = missing;
    CHECK(!transfer(lin,geom()).diagnostics.empty());
}

void transferWindowTests() {
    struct Channel { double start, stop, vt, vd, step; };
    for (auto [start, stop, vt, vd, step] : {Channel{-4,14,2.5,15,.2}, Channel{-12,8,-4.5,10,.2},
            Channel{6,-14,-2,-20,.2}, Channel{8,-12,3.5,-15,.2}, Channel{.2,-1.5,-.5,-1,.02},
            Channel{4,-10,-1,-15,.01}}) {
        Sweep s;
        s.meta["VDS"] = number(vd);
        s.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}}};
        const double sign = vd > 0 ? 1. : -1.;
        const double knee = step == .02 ? .1 : 1., swing = step == .02 ? .075 : 1.;
        for (int i = 0; i <= std::lround(std::abs(stop-start)/step); ++i) {
            const double x = start + sign*i*step, drive = sign*(x-vt);
            s.columns[0].values.push_back(x);
            s.columns[1].values.push_back(sign * std::max(1e-14, 1e-7 *
                (drive < knee ? knee*knee*std::pow(10.,(drive-knee)/swing) : drive*drive)));
        }
        auto a = transfer(s,geom());
        CHECK(near(result(a,"VT").value,vt,2e-9) && near(result(a,"mu_sat").value,2.,2e-9));
        CHECK(near(result(a,"SS").value,1000*swing,2e-9));
    }
    Sweep coarse;
    coarse.meta["VDS"] = "0.1";
    coarse.columns = {{Role::VG,"VG",{0,1,2,3}},{Role::ID,"ID",{1e-10,2e-6,2.7e-6,4e-6}}};
    auto a = transfer(coarse,geom());
    CHECK(result(a,"VT").status == "Warn" && result(a,"VT").n == 3);
    CHECK(result(a,"gm_max").reason == "Moderate on-state linearity (R2 < 0.98).");
    coarse.columns = {{Role::VG,"VG",{0,.1,.2,.3,.4}}, {Role::ID,"ID",{}}, {Role::IG,"IG",Vector<double>(5,1e-14)}};
    for (double logId : {-10.,-9.9,-9.71,-9.66,-7.}) coarse.columns[1].values.push_back(std::pow(10.,logId));
    a = transfer(coarse,geom());
    CHECK(!has(a,"VT") && result(a,"SS").status == "Warn" && result(a,"SS").n == 4);
}

void transferPolarityTests() {
    for (double bias : {.1, 20.}) for (double vt : {-2., 0., 2.5}) for (bool reversed : {false,true}) {
        Sweep n;
        n.meta["VDS"] = number(bias);
        n.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}},{Role::IG,"IG",{}},{Role::VD,"VD",{}}};
        auto addRow = [&](int i, double shift) {
            const double drive = .25*i-shift;
            const double amps = drive < 1 ? 1e-7*std::pow(10.,drive-1) :
                bias > 1 ? 1e-7*drive*drive : 1e-7*(drive-bias/2);
            n.columns[0].values.push_back(vt+.25*i);
            n.columns[1].values.push_back(amps);
            n.columns[2].values.push_back(1e-12);
            n.columns[3].values.push_back(bias);
        };
        for (int i = -20; i <= 40; ++i) addRow(i,0);
        for (int i = 40; i >= -20; --i) addRow(i,.5);
        if (reversed) for (auto& column : n.columns) std::ranges::reverse(column.values);
        auto p = n;
        p.meta["VDS"] = number(-bias);
        for (size_t c : {0u,1u,3u}) for (double& v : p.columns[c].values) v = -v;
        const auto a = transfer(n,geom()), b = transfer(p,geom());
        for (auto branch : {"Forward","Reverse"}) {
            for (auto key : {"VT","Von"}) {
                const double v = result(a,key,branch).value;
                CHECK(std::isfinite(v) && result(b,key,branch).value == -v);
            }
            for (auto key : {bias > 1 ? "mu_sat" : "mu_lin","SS","Ion/Ioff"}) {
                const double v = result(a,key,branch).value;
                CHECK(v > 0 && near(result(b,key,branch).value,v,1e-12));
            }
        }
        CHECK(!has(a,bias > 1 ? "mu_lin" : "mu_sat") && !has(b,bias > 1 ? "mu_lin" : "mu_sat"));
        const double delta = result(a,"DeltaVT").value;
        CHECK(near(std::abs(delta),.5,1e-12) && result(b,"DeltaVT").value == -delta);
    }
}

void transferCounterexamples() {
    const double inf = std::numeric_limits<double>::infinity();
    const auto source = saturation(false);
    const Override logWindow{"SS","Forward",0,2.5,"Inspect measured log slope"};
    for (bool all : {false,true}) {
        auto s = source;
        for (size_t i = 0; i < s.columns[0].values.size(); ++i)
            if (all || i%3 == 0) s.columns[2].values[i] = std::abs(s.columns[1].values[i])/2;
        const auto automatic = result(transfer(s,geom()),"SS");
        CHECK(automatic.status == "Err" && automatic.reason.find("leakage") != Text::npos);
        const auto reviewed = result(transfer(s,geom(),{&logWindow,1}),"SS");
        CHECK(reviewed.status == "Reviewed" && reviewed.reason == logWindow.reason+" [leakage-limited]");
        CHECK(reviewed.n == 6 && near(reviewed.value,1000,1e-12));
    }
    for (double bad : {missing,inf,-inf,0.}) {
        auto s = source;
        s.columns[1].values[10] = bad;  // 1 V is interior to the reviewed log interval.
        const auto a = transfer(s,geom(),{&logWindow,1});
        CHECK(result(a,"SS").status == "Err");
        CHECK(a.diagnostics.empty() == (bad == 0));
        for (const auto& curve : a.curves) if (curve.key == "S") CHECK(std::isnan(curve.points.at(10).y));
        const auto automatic = result(transfer(s,geom()),"SS");
        CHECK(automatic.status == "Err" || automatic.xMax < 1 || automatic.xMin > 1);
    }
    for (double bad : {missing,inf,-inf}) {
        auto s = source;
        s.columns[0].values[20] = bad;
        const auto a = transfer(s,geom());
        CHECK(a.diagnostics.back() == "1 invalid transfer row(s).");
        for (const auto& curve : a.curves) if (curve.key == "gm" || curve.key == "mu" || curve.key == "S")
            for (size_t i : {19u,20u,21u}) CHECK(std::isnan(curve.points.at(i).y));
    }
    for (auto [lo,hi] : {std::pair{2.,1.}, {1.,1.}, {30.,40.}, {.9,1.1}, {-inf,2.}}) {
        auto w = logWindow;
        w.xMin = lo; w.xMax = hi;
        const auto ss = result(transfer(source,geom(),{&w,1}),"SS");
        CHECK(ss.status == "Err" && !ss.reason.empty());
    }
    for (int distinct : {2,3,4}) for (int repeats : {1,3,6}) {
        Sweep s;
        s.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}},{Role::IG,"IG",{}}};
        for (int i = 0; i < distinct; ++i) for (int j = 0; j < repeats; ++j) {
            s.columns[0].values.push_back(.5*i);
            s.columns[1].values.push_back(std::pow(10.,-11+.5*i));
            s.columns[2].values.push_back(1e-13);
        }
        s.columns[0].values.push_back(3);
        s.columns[1].values.push_back(1e-6);
        s.columns[2].values.push_back(1e-13);
        const auto autoSS = result(transfer(s,geom()),"SS");
        const auto manualSS = result(transfer(s,geom(),{&logWindow,1}),"SS");
        if ((autoSS.status == "Err") != (distinct < 4))
            std::fprintf(stderr,"SS with %d voltages, %d repeats: %g (%s)\n",distinct,repeats,autoSS.value,autoSS.reason.c_str());
        CHECK((autoSS.status == "Err") == (distinct < 4));
        CHECK((manualSS.status == "Err") == (distinct < 3));
        if (distinct >= 3) CHECK(manualSS.status == "Reviewed" && near(manualSS.value,1000,1e-12));
        if (distinct >= 4) CHECK(near(autoSS.value,1000,1e-12));
    }
    for (double bias : {0.,-0.,.1,20.}) for (size_t repeats : {1u,3u,6u}) {
        Sweep s;
        s.meta["VDS"] = number(bias);
        s.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}}};
        for (double vg : {2.,3.}) for (size_t i = 0; i < repeats; ++i) {
            s.columns[0].values.push_back(vg);
            s.columns[1].values.push_back(vg == 2. ? 1e-7 : 3e-7);
        }
        const Override vtWindow{"VT","Forward",1.5,3.5,"Check duplicate samples"};
        const Override ssWindow{"SS","Forward",1.5,3.5,"Check duplicate samples"};
        const auto a = transfer(s,geom());
        const auto reviewed = transfer(s,geom(),{&vtWindow,1});
        CHECK(!has(a,"VT") && !has(a,"mu_lin") && !has(a,"mu_sat") && !has(a,"SS"));
        CHECK(result(reviewed,"VT").status == "Err");
        CHECK(result(transfer(s,geom(),{&ssWindow,1}),"SS").status == "Err");
        if (bias == 0) CHECK(result(a,"VT").reason.find("nonzero drain bias") != Text::npos);
        for (const auto& curve : a.curves) if (curve.key == "gm" && repeats >= 3)
            CHECK(std::isnan(curve.points[1].y));
    }
    for (bool repeatedTurn : {false,true}) {
        auto s = saturation(true);
        if (!repeatedTurn) for (auto& c : s.columns) c.values.erase(c.values.begin()+33);
        const auto a = transfer(s,geom());
        CHECK(result(a,"direction","Forward").value == -1 && result(a,"direction","Reverse").value == 1);
        CHECK(a.curves[0].points.size() == 33 && a.curves[6].points.size() == 33);
        CHECK(a.curves[0].points.back().x == a.curves[6].points.front().x);
        CHECK((a.curves[0].points.back().y != a.curves[6].points.front().y) == repeatedTurn);
    }
    // A short out-of-order run is split at its reversals in acquisition order.
    Sweep unsorted;
    unsorted.meta["VDS"] = "20";
    unsorted.columns = {{Role::VG,"VG",{0,2,1,3}}, {Role::ID,"ID",{0,4,1,9}}};
    const auto a = transfer(unsorted,geom());
    CHECK(!has(a,"VT") && !has(a,"SS"));
    CHECK(result(a,"direction","Forward").value == 1);
    CHECK(result(a,"direction","Reverse").value == -1);
    CHECK(result(a,"direction","Forward 2").value == 1);
    CHECK(a.curves[0].points.back().x == 2 && a.curves[5].points.back().x == 1 && a.curves[10].points.back().x == 3);
}

void dielectricTests() {
    auto g = geom();
    Sweep s;
    s.columns = {{Role::VG,"VG",{-2,-1,0,1,2,3,4,5}},
                 {Role::C,"C",{1e-12,1e-12,1e-12,2e-12,3e-12,4e-12,4e-12,4e-12}}};
    CHECK(near(result(dielectric(s,g),"Ci").value,40));
    Sweep dual = s;
    for (auto& col : dual.columns) {
        auto reverse = col.values;
        col.values.insert(col.values.end(),reverse.rbegin()+1,reverse.rend());
    }
    CHECK(near(result(dielectric(dual,g),"Ci").value,40));
    s.columns[1].values.back() = 8e-12;
    CHECK(!has(dielectric(s,g),"Ci"));
    s.columns = {{Role::F,"Hz",{100,10000}},{Role::C,"C",{3e-12,1e-12}}};
    CHECK(near(result(dielectric(s,g),"Ci").value,20));
    CHECK(!has(dielectric(s,g,10),"Ci"));
    g.areaCm2 = 0;
    CHECK(!has(dielectric(s,g),"Ci"));
    g.ciSource = "stack"; g.epsilonR = 3.9; g.thicknessNm = 100;
    CHECK(near(resolvedCi(g),34.53133246992));
}

void outputTests() {
    Sweep s;
    s.columns = {{Role::VG,"VG",{}},{Role::VD,"VD",{}},{Role::ID,"ID",{}}};
    for (int gate = 1; gate <= 2; ++gate) for (int i = 0; i <= 20; ++i) {
        const double d = .05*i;
        const double jitter = (i % 3 == 1 ? .0002 : i % 3 == 2 ? -.0002 : 0.);
        s.columns[0].values.push_back(-gate + jitter);
        s.columns[1].values.push_back(-d);
        s.columns[2].values.push_back(-gate*(d <= .25 ? d*1e-3 : 2e-4 + 2e-5*d));
    }
    Override rev{"gds","VGS=-1 V",-1,-.75,"Tail beyond the knee"};
    const auto a = output(s,{&rev,1});
    CHECK(a.curves.size() == 2 && a.curves[0].points.size() == 21);
    const auto& high = result(a,"gds","VGS=-1 V");
    CHECK(high.status == "Reviewed" && high.reason == rev.reason && high.xMin == -1);
    CHECK(near(high.value,2e-5) && near(result(a,"ro","VGS=-1 V").value,5e4));
    CHECK(near(result(a,"Ron","VGS=-2 V").value,500));
    CHECK(near(result(a,"VA","VGS=-1 V").value,10));
    CHECK(near(result(a,"lambda","VGS=-1 V").value,.1));
    auto legacy = s;
    legacy.columns.erase(legacy.columns.begin());
    legacy.meta["VGS"] = "0.0001";
    rev.branch = "VGS=0.0001 V";
    CHECK(result(output(legacy,{&rev,1}),"gds",rev.branch).status == "Reviewed");
    for (size_t i = 0; i < s.columns[1].values.size(); ++i)
        if (s.columns[1].values[i] < -.5) s.columns[2].values[i] = -2e-4;
    const auto flat = output(s);
    CHECK(result(flat,"gds").value == 0 && result(flat,"lambda").value == 0 && !has(flat,"ro"));
    for (size_t i = 0; i < s.columns[1].values.size(); ++i)
        if (s.columns[1].values[i] < -.5) s.columns[2].values[i] -= 1e-5*s.columns[1].values[i];
    const auto ndc = output(s);
    CHECK(near(result(ndc,"gds").value,-1e-5) && near(result(ndc,"ro").value,1e5));
}

void tlmTests() {
    px::Vector<Sweep> sweeps(3);
    px::Vector<TlmInput> items;
    auto g = geom(); g.lengthUm = missing;
    const px::Vector<px::Text> names{"L10.csv","cohort/20/read.csv","cohort/L40/read.csv"};
    for (size_t i = 0; i < 3; ++i) {
        const double length = 10.*(1u << i);
        auto& s = sweeps[i];
        s.meta["VDS"] = "-0.1";
        s.columns = {{Role::VG,"VG",{}},{Role::ID,"ID",{}},{Role::IS,"IS",{}}};
        for (int gate = 1; gate <= 3; ++gate) {
            const double rsh = 1e5/gate;
            const double resistance = 2000 + length/100*rsh;
            const double jitter = i == 1 ? .0002 : i == 2 ? -.0002 : 0.;
            s.columns[0].values.push_back(gate + jitter);
            s.columns[1].values.push_back(-.15/resistance);
            s.columns[2].values.push_back(.1/resistance);
        }
        items.push_back({&s,g,names[i]});
    }
    auto a = tlm(items);
    CHECK(near(result(a,"Rc","VGS=1 V").value,1000));
    CHECK(near(result(a,"2Rc","VGS=2 V").value,2000));
    CHECK(near(result(a,"Rsh","VGS=2 V").value,50000));
    CHECK(near(result(a,"RcW","VGS=2 V").value,10));
    CHECK(near(result(a,"LT","VGS=2 V").value,2));
    CHECK(near(result(a,"mu0","VGS=2 V").value,1000));
    CHECK(a.diagnostics.size() == 3 && a.diagnostics[1] == "cohort/20/read.csv: L inferred from path");
    CHECK(!has(tlm(std::span<const TlmInput>(items).first(2)),"Rsh"));
    for (auto& s : sweeps) {
        auto leakage = s.columns.back();
        leakage.role = Role::IG;
        for (auto& value : leakage.values) value /= 4;
        s.columns.push_back(std::move(leakage));
    }
    CHECK(has(tlm(items),"Rsh") && !has(tlm(items,{},5),"Rsh"));
    for (auto& s : sweeps) s.columns.pop_back();
    for (auto& s : sweeps) {
        s.columns.erase(s.columns.begin());
        for (auto& c : s.columns) c.values.resize(1);
    }
    CHECK(near(result(tlm(items),"Rc","Ohmic").value,1000));
    for (auto& s : sweeps) {
        for (auto& c : s.columns) {
            const double fixed = c.values[0];
            c.values = {fixed*1.998,fixed*2.002};
        }
        s.columns.push_back({Role::VD,"VD",{-.1998,-.2002}});
    }
    CHECK(near(result(tlm(items),"Rc","Ohmic").value,1000));
    for (auto& s : sweeps) {
        s.columns.pop_back();
        for (auto& c : s.columns) c.values.resize(1);
    }
    for (size_t i = 0; i < sweeps.size(); ++i) {
        const double resistance = 10000.*(1u << i) - .1;
        sweeps[i].columns[0].values[0] = -.1/resistance;
        sweeps[i].columns[1].values[0] = .1/resistance;
    }
    const auto negative = tlm(items);
    CHECK(near(result(negative,"Rsh").value,1e5));
    for (auto key : {"RcW","2Rc","Rc","LT"})
        CHECK(!has(negative,key) && result(negative,key).reason == "Negative contact intercept.");
    const Override review{"Rsh","Ohmic",10,40,"Review length series"};
    const auto reviewed = tlm(items,{&review,1});
    CHECK(result(reviewed,"Rsh").status == "Reviewed" && result(reviewed,"Rsh").reason == review.reason);
    CHECK(result(reviewed,"2Rc").status == "Err" && result(reviewed,"2Rc").reason == "Negative contact intercept.");
    for (auto [lo,hi] : {std::pair{40.,10.}, {20.,20.}, {50.,60.}, {9.,11.}}) {
        auto w = review;
        w.xMin = lo; w.xMax = hi;
        const auto rejected = result(tlm(items,{&w,1}),"Rsh");
        CHECK(rejected.status == "Err" && !rejected.reason.empty());
    }
    for (size_t i = 0; i < sweeps.size(); ++i) {
        const double resistance = 50000. - 10000.*(1u << i);
        sweeps[i].columns[0].values[0] = -.1/resistance;
        sweeps[i].columns[1].values[0] = .1/resistance;
    }
    const auto downhill = result(tlm(items,{&review,1}),"Rsh");
    CHECK(downhill.status == "Err" && downhill.reason.find("TLM slope") != Text::npos &&
          downhill.reason.find(review.reason) != Text::npos);
    sweeps[0].columns[0].values[0] = missing;
    CHECK(!has(tlm(items),"Rsh"));
}

void statisticsTests() {
    const double v[] = {1,3,missing};
    auto s = summarize("Ion",v);
    CHECK(s.n == 2 && s.rejected == 1 && near(s.mean,2) && near(s.sd,std::sqrt(2.0)));
    CHECK(near(s.cov,50*std::sqrt(2.0)) && !std::isfinite(s.gsd));
    s = summarize("Ioff",v);
    CHECK(near(s.gsd,std::exp(std::log(3.)/std::sqrt(2.))) && !std::isfinite(s.cov));
    const double zero[] = {0,2};
    s = summarize("Ioff",zero);
    CHECK(s.n == 2 && s.mean == 1 && !std::isfinite(s.gsd));
    s = summarize("DeltaVT",v);
    CHECK(s.n == 2 && !std::isfinite(s.cov) && !std::isfinite(s.gsd));
    s = summarize("SS",std::span<const double>(v,1));
    CHECK(s.n == 1 && !std::isfinite(s.sd) && !std::isfinite(s.cov));
}
} // namespace

void test_physics() {
    transferTests();
    transferWindowTests();
    transferPolarityTests();
    transferCounterexamples();
    dielectricTests();
    outputTests();
    tlmTests();
    statisticsTests();
}
