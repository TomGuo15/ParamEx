#include "tables.h"
#include <algorithm>
#include <cstdlib>
#include <cmath>

namespace px {
namespace {
Cell numericCell(double value) {
    return std::isfinite(value) ? Cell(value) : Cell{};
}
struct Unit { const char* name=""; double factor=1; };
Unit displayUnit(std::string_view key,const Vector<double>& values) {
    const bool current=key=="Ion" || key=="Ioff" || key=="Isat";
    const bool gm=key=="gm_max" || key=="gds" || key=="g_ohmic";
    if (current || gm) {
        auto magnitude=quantile(values,0.5);
        if (magnitude<1e-9) return {current?"pA":"pS",1e12};
        if (magnitude<1e-6) return {current?"nA":"nS",1e9};
        if (magnitude<1e-3) return {current?"µA":"µS",1e6};
        if (magnitude<1) return {current?"mA":"mS",1e3};
        return {current?"A":"S"};
    }
    static constexpr struct { const char* metric; const char* unit; } units[] = {
        {"VT","V"},{"Von","V"},{"DeltaVT","V"},{"VA","V"},{"SS","mV/dec"},
        {"mu_lin","cm²/(V·s)"},{"mu_sat","cm²/(V·s)"},{"mu0","cm²/(V·s)"},
        {"Ci","nF/cm²"},{"K","A/V²"},{"Rsh","Ω/□"},{"RcW","Ω·cm"},{"LT","µm"},
        {"Rc","Ω"},{"2Rc","Ω"},{"ro","Ω"},{"Ron","Ω"},{"lambda","1/V"}
    };
    for (const auto& u:units) if (key==u.metric) return {u.unit};
    return {};
}
void appendText(Vector<Cell>& row,std::initializer_list<std::string_view> fields) {
    for (auto field:fields) row.emplace_back(std::in_place_type<Text>,field);
}
void appendNumbers(Vector<Cell>& row,std::initializer_list<double> values) {
    for (double value:values) row.push_back(numericCell(value));
}
Vector<Cell>& addResultRow(Grid& grid,const Result& r) {
    auto& row=grid.emplace_back();
    appendText(row,{r.cohort,r.substrate,r.device,r.family,r.source,r.sweep,r.condition});
    return row;
}
struct Quantity {
    std::string_view key;
    Vector<double> magnitudes;
    Unit unit;
    Spread spread;
};
bool internalMetric(std::string_view key) {
    return key=="direction" || key=="rows";
}
auto findQuantity(Vector<Quantity>& columns,std::string_view key) {
    return std::lower_bound(columns.begin(),columns.end(),key,[](const Quantity& q,std::string_view k) {
        return q.key<k;
    });
}
int compareCondition(const DeviceAverage& a,const DeviceAverage& b) {
    if (int c=a.result->family.compare(b.result->family)) return c;
    if (int c=a.result->condition.compare(b.result->condition)) return c;
    return a.metric->branch.compare(b.metric->branch);
}
int compareGroup(const DeviceAverage& a,const DeviceAverage& b) {
    if (int c=a.result->cohort.compare(b.result->cohort)) return c;
    return compareCondition(a,b);
}
int compareDevice(const DeviceAverage& a,const DeviceAverage& b) {
    if (int c=compareCondition(a,b)) return c;
    if (int c=a.metric->key.compare(b.metric->key)) return c;
    if (int c=a.result->cohort.compare(b.result->cohort)) return c;
    if (int c=a.result->substrate.compare(b.result->substrate)) return c;
    return a.result->device.compare(b.result->device);
}
}

Vector<DeviceAverage> deviceAverages(std::span<const Result> results) {
    Vector<DeviceAverage> rows;
    for (const auto& r:results) for (const auto& m:r.analysis.metrics)
        if (!internalMetric(m.key)) rows.push_back({&r,&m,m.status=="Err" ? missing : m.value});
    if (rows.empty()) return rows;
    std::qsort(rows.data(),rows.size(),sizeof(DeviceAverage),[](const void* a,const void* b) {
        return compareDevice(*static_cast<const DeviceAverage*>(a),*static_cast<const DeviceAverage*>(b));
    });
    size_t written=0;
    for (size_t i=0;i<rows.size();) {
        auto row=rows[i];
        size_t n=0;
        double average=0;
        do {
            const double value=rows[i++].value;
            if (std::isfinite(value)) average+=(value-average)/++n;
        } while (i<rows.size() && compareDevice(row,rows[i])==0);
        row.value=n ? average : missing;
        rows[written++]=row;
    }
    rows.resize(written);
    return rows;
}

Vector<Sheet> resultTables(std::span<const Result> results) {
    Vector<Sheet> sheets(3);
    auto& detail=sheets[0];
    auto& summary=sheets[1];
    auto& diag=sheets[2];
    detail.name="Results";
    appendText(detail.rows.emplace_back(),{"Cohort","Substrate","Device","Family","Source","Sweep","Condition","Branch",
        "Metric","Value","Unit","Status","Reason","xMin","xMax","R²","Points","Slope (native units)","Intercept (native units)"});
    diag.name="Diagnostics";
    appendText(diag.rows.emplace_back(),{"Cohort","Substrate","Device","Family","Source","Sweep","Condition","Status","Diagnostic"});
    Vector<Quantity> quantities;
    for (auto& r:results) for (auto& m:r.analysis.metrics) {
        auto q=findQuantity(quantities,m.key);
        if (q==quantities.end() || q->key!=m.key) q=quantities.insert(q,{m.key,{}, {},spreadFor(m.key)});
        if (std::isfinite(m.value) && m.value!=0) q->magnitudes.push_back(std::abs(m.value));
    }
    for (auto& q:quantities) q.unit=displayUnit(q.key,q.magnitudes);
    for (auto& r:results) {
        for (const auto& reason:r.analysis.diagnostics) {
            auto& row=addResultRow(diag.rows,r);
            appendText(row,{r.analysis.metrics.empty() ? "Err" : "Warn",reason});
        }
        if (r.analysis.metrics.empty()) {
            auto& row=addResultRow(detail.rows,r);
            row.resize(row.size()+4);
            appendText(row,{"Err",r.analysis.diagnostics.empty() ? "No supported measurement" : r.analysis.diagnostics.front()});
        }
        for (auto& m:r.analysis.metrics) {
            const auto& u=findQuantity(quantities,m.key)->unit;
            auto& row=addResultRow(detail.rows,r);
            appendText(row,{m.branch,m.key});
            row.push_back(numericCell(m.value*u.factor));
            appendText(row,{u.name,m.status,m.reason});
            appendNumbers(row,{m.xMin,m.xMax,m.r2,m.n ? static_cast<double>(m.n) : missing,m.slope,m.intercept});
        }
    }
    summary.name="Summary";
    appendText(summary.rows.emplace_back(),{"Cohort","Family","Condition","Branch"});
    appendText(summary.rows.emplace_back(),{"","","",""});
    for (const auto& q:quantities) {
        if (internalMetric(q.key)) continue;
        auto policy=q.spread;
        auto& names=summary.rows[0];
        auto& stats=summary.rows[1];
        Text label(q.key);
        if (q.unit.name[0]) label.append(" (").append(q.unit.name).append(")");
        for (auto col:{"Mean","SD","CoV (%)","GSD","n","n_rejected"}) {
            if (std::string_view(col)=="CoV (%)" && policy!=Spread::cov) continue;
            if (std::string_view(col)=="GSD" && policy!=Spread::gsd) continue;
            names.emplace_back(label); stats.emplace_back(col);
        }
    }
    auto devices=deviceAverages(results);
    if (!devices.empty()) std::qsort(devices.data(),devices.size(),sizeof(DeviceAverage),[](const void* a,const void* b) {
        const auto& l=*static_cast<const DeviceAverage*>(a);
        const auto& r=*static_cast<const DeviceAverage*>(b);
        if (int c=compareGroup(l,r)) return c;
        return l.metric->key.compare(r.metric->key);
    });
    for (size_t i=0;i<devices.size();) {
        const auto& group=devices[i];
        const auto& r=*group.result;
        auto& row=summary.rows.emplace_back();
        appendText(row,{r.cohort,r.family,r.condition,group.metric->branch});
        for (auto& q:quantities) {
            if (internalMetric(q.key)) continue;
            Vector<double> perDevice;
            while (i<devices.size() && compareGroup(group,devices[i])==0 && devices[i].metric->key==q.key)
                perDevice.push_back(devices[i++].value);
            auto s=summarize(q.key,perDevice);
            row.push_back(numericCell(s.mean*q.unit.factor)); row.push_back(numericCell(s.sd*q.unit.factor));
            if (q.spread==Spread::cov) row.push_back(numericCell(s.cov));
            if (q.spread==Spread::gsd) row.push_back(numericCell(s.gsd));
            row.emplace_back(static_cast<double>(s.n));
            row.emplace_back(static_cast<double>(s.rejected));
        }
    }
    return sheets;
}

Text writeCsv(const Grid& rows, Text& error) {
    if (!error.empty()) return {};
    Text out;
    for (auto& row:rows) {
        for (size_t i=0;i<row.size();++i) {
            if (i) out+=',';
            if (auto v=std::get_if<double>(&row[i])) {
                out+=number(*v,error);
                if (!error.empty()) return {};
            }
            if (auto text=std::get_if<Text>(&row[i])) {
                bool quote=text->find_first_of(",\"\r\n")!=text->npos;
                if (quote) out+='"';
                if (text->find_first_of("=+-@")==0) out+='\'';
                if (!quote) { out+=*text; continue; }
                for (char c:*text) { if (c=='"') out+='"'; out+=c; }
                out+='"';
            }
        }
        out+="\r\n";
    }
    return out;
}
}
