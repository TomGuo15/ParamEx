#include "test.h"
#include "platform/files.h"
#include "core/utf.h"
#include <filesystem>
#include <fstream>
#include "app/extract.h"
#include "ui/workspace.h"
#include "ui/studio_impl.h"
#include "io/session.h"
#include "io/tables.h"
#include <chrono>
#include <cmath>

using namespace px;
namespace fs=std::filesystem;
static px::Text utf8Path(const fs::path& path) {
    auto text=path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()),text.size()};
}
void test_tables() {
    px::Text error;
    px::Vector<Result> results;
    for (double value:{1.,3.,6.}) {
        Result r{"test","sample",value==6 ? "B" : "A","Transfer","sweep.csv","","VDS=10 V",{}};
        for (auto key:{"VT","Ion","Ioff"}) {
            Metric m;
            m.key=key; m.branch="Forward"; m.value=value;
            r.analysis.metrics.push_back(m);
        }
        results.push_back(r);
    }
    auto rejected = results.back();
    rejected.device = "C";
    for (auto& m : rejected.analysis.metrics) m.status = "Err";
    results.push_back(rejected);
    for (auto key : {"direction", "rows"}) {
        auto& m = results.back().analysis.metrics.emplace_back();
        m.key = key;
        m.branch = "Metadata";
        m.value = 1;
    }
    auto sheets=resultTables(results);
    auto bytes=writeWorkbook(sheets,error);
    CHECK(error.empty());
    auto decoded=readWorkbook(bytes,error);
    CHECK(error.empty());
    CHECK(decoded.size()==3);
    const auto& summary=decoded[1].rows;
    CHECK(summary.size()==3);
    bool sawGsd=false,sawCov=false;
    for (size_t i=4;i<summary[0].size();++i) {
        auto key=std::get<px::Text>(summary[0][i]);
        auto stat=std::get<px::Text>(summary[1][i]);
        double value=std::get<double>(summary[2][i]);
        CHECK(key!="direction" && key!="rows");
        if (stat=="Mean") CHECK(value==4);
        if (stat=="n") CHECK(value==2);
        if (stat=="n_rejected") CHECK(value==1);
        if (stat=="GSD") { CHECK(key.starts_with("Ioff") && std::abs(value-std::exp(std::log(3.)/std::sqrt(2.)))<1e-12); sawGsd=true; }
        if (stat=="CoV (%)") { CHECK(key.starts_with("Ion") && std::abs(value-std::sqrt(8.)*25)<1e-12); sawCov=true; }
    }
    CHECK(sawGsd && sawCov);
    Result transfer{"test","sample","D","Transfer","","","",{}};
    auto& ss=transfer.analysis.metrics.emplace_back();
    ss.key="SS"; ss.branch="Forward"; ss.value=1000;
    auto ssTables=resultTables({&transfer,1});
    CHECK(ui::metricUnit(ss.key)=="mV/dec" && ui::fmt(ss.value)=="1000");
    const auto& detail=ssTables[0].rows[1];
    const auto& bottom=ssTables[1].rows;
    CHECK(std::get<double>(detail[9])==ss.value && std::get<px::Text>(detail[10])==ui::metricUnit(ss.key));
    CHECK(std::get<px::Text>(bottom[0][4])=="SS (mV/dec)" && std::get<double>(bottom[2][4])==ss.value);
    CHECK(writeCsv({{px::Text("a,b\"c"),1.2345678901234567}},error)=="\"a,b\"\"c\",1.2345678901234567\r\n");
    CHECK(writeCsv({{px::Text("=a,b"),px::Text("+x"),px::Text("-3"),px::Text("@note"),-3.}},error)==
          "\"'=a,b\",'+x,'-3,'@note,-3\r\n");
    CHECK(writeCsv({{1.0,missing}},error).empty() && error=="non-finite number");
}

static void test_paths() {
    Text error;
    CHECK(parentPath(R"(C:\試料\run.csv)")=="C:/試料");
    CHECK(fileName(R"(C:\試料\run.csv)")=="run.csv");
    CHECK(relativePath("C:/Å/試料/run.csv","c:/å/Archive",error)=="../試料/run.csv");
    CHECK(relativePath("D:/試料/run.csv","C:/lab",error)=="D:/試料/run.csv");
    CHECK(relativePath("C:/a/b.csv","D:/x/y",error)=="C:/a/b.csv" && error.empty());
    CHECK(relativePath("//server/data/run.csv","//SERVER/archive",error)=="//server/data/run.csv");
    CHECK(relativePath("//server/data/run.csv","//SERVER/Data",error)=="run.csv");
    CHECK(relativePath("C:/lab","C:/lab",error)=="." && error.empty());
    CHECK(absolutePath("invalid\xff",error).empty() && error==invalidUnicode);
    error.clear();
    CHECK(joinPath("C:/lab",Text("a\0b",3),error).empty() && error=="Embedded NUL in Windows text");
}
void test_extraction() {
    test_paths();
    px::Text error;
    auto read = [&](const px::Text& path) {
        auto bytes = readBytes(path,error);
        CHECK(error.empty());
        return bytes;
    };
    auto dir=fs::temp_directory_path()/("paramex-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    const auto base=utf8Path(dir);
    const auto first=base+"/試料.csv", second=base+"/測定.csv";
    CHECK(writeBytes(first,"new",error) && writeBytes(second,"existing",error));
    CHECK(!renameFile(first,second,error) && error.starts_with("Cannot rename"));
    error.clear();
    CHECK(read(first)=="new" && read(second)=="existing");
    CHECK(writeBytes(base+"/cap.csv","VG (V),C (F)\n0,1e-11\n1,2e-11\n2,2e-11\n3,2e-11\n4,2e-11\n",error));
    auto invalidPath=base+"/cap.csv"+'\0'+"suffix";
    CHECK(readBytes(invalidPath,error).empty() && error=="Embedded NUL in Windows text");
    error.clear();
    const auto dataDir=base+"/曲線 café";
    const auto capFile=dataDir+"/capacité 測定.csv";
    CHECK(makeDirectory(dataDir,error));
    const auto original=read(base+"/cap.csv");
    CHECK(writeBytes(capFile,original,error) && read(capFile)==original);
    CHECK(listFiles(dataDir,error)==Vector<Text>{capFile} && error.empty());
    for (const Text& suffix : {Text("\0suffix",7), Text("\xc0\xaf"), Text("\xed\xa0\x80"), Text("\xff")}) {
        const auto bad=capFile+suffix;
        const std::string_view reason=suffix.front()=='\0' ? "Embedded NUL in Windows text" : invalidUnicode;
        CHECK(readBytes(bad,error).empty() && error==reason);
        error.clear();
        CHECK(!writeBytes(bad,"must never reach the valid path",error) && error==reason);
        error.clear();
        CHECK(listFiles(bad,error).empty() && error==reason);
        error.clear();
        CHECK(relativePath(bad,base,error).empty() && error==reason);
        error.clear();
        CHECK(relativePath(capFile,bad,error).empty() && error==reason);
        error.clear();
        CHECK(read(capFile)==original);
    }
    Workspace unicode;
    CHECK(unicode.load({&capFile,1},error) && unicode.results.size()==1);
    const auto reviewDir=base+"/séance 保存";
    const auto reviewFile=reviewDir+"/revue 曲線.paramex";
    CHECK(makeDirectory(reviewDir,error) && unicode.save(reviewFile,error));
    const auto unicodeSession=readSession(read(reviewFile),error);
    CHECK(error.empty() && unicodeSession.cohorts.at(0).substrates.at(0).devices.at(0).files.at(0).path ==
          "../曲線 café/capacité 測定.csv");
    Workspace unicodeRestored;
    CHECK(unicodeRestored.load({&reviewFile,1},error) && unicodeRestored.results.size()==1);
    CHECK(joinPath(reviewDir,unicodeRestored.results.front().source,error)==capFile && error.empty());
    CHECK(unicodeRestored.matchesSavedSession(reviewFile));
    px::Text transferCsv="VDS,-20\nVG,ID,IG\n";
    for (int i=-12;i<=20;++i) {
        double t=.5*i;
        double amps=t<1 ? 1e-7*std::pow(10.,t-1) : 1e-7*t*t;
        transferCsv+=number(-t)+","+number(-amps)+",1e-12\n";
    }
    CHECK(writeBytes(base+"/transfer.csv",transferCsv,error));
    auto session=readSession(R"({"cohorts":[{"name":"Film","geometry":{"widthUm":100,"lengthUm":10,"areaCm2":0.01},"substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"cap.csv"}]},{"name":"TFT","files":[{"path":"transfer.csv"}]}]}]}]})",error);
    CHECK(error.empty());
    auto& tft=session.cohorts.front().substrates.front().devices.back();
    auto& review=tft.overrides.emplace_back();
    review.source="transfer.csv"; review.sweep="transfer.csv"; review.metric="VT";
    review.branch="Forward"; review.xMin=-10; review.xMax=-6; review.reason="High-bias interval";
    auto project=writeSession(session,error);
    CHECK(error.empty() && writeBytes(base+"/project.paramex",project,error));
    px::Vector<px::Text> inputs={base+"/project.paramex"};
    Workspace w;
    CHECK(w.load(inputs,error));
    CHECK(w.results.size()==2 && w.results[0].family=="CV");
    CHECK(!w.review(0,{"Ci","C-V",2,4,"  "},error) && !error.empty() && w.device(0)->overrides.empty());
    CHECK(!w.applyCi(1,error) && !error.empty());
    CHECK(!w.exportTable(base+"/bad.extension",error) && !error.empty());
    auto draft=w.previewFit(0,{"Ci","C-V",2,4,""});
    CHECK(draft.n==3 && std::isfinite(draft.value) && w.device(0)->overrides.empty());
    CHECK(w.results[0].analysis.metrics.front().status=="Auto");
    CHECK(w.review(0,{"Ci","C-V",2,4,"Stable accumulation plateau"},error));
    CHECK(w.results[0].analysis.metrics.front().status=="Reviewed");
    CHECK(w.results[0].analysis.metrics.front().n==3);
    w.device(0)->reviewed=true;
    CHECK(w.save(base+"/reviewed.paramex",error));
    Workspace restored;
    px::Vector<px::Text> savedInput={base+"/reviewed.paramex"};
    CHECK(restored.load(savedInput,error));
    CHECK(restored.matchesSavedSession(savedInput.front()));
    auto alternate = read(savedInput.front());
    const Text width = "\"widthUm\":100";
    auto at = alternate.find(width);
    CHECK(at != Text::npos);
    alternate.replace(at,width.size(),"\"widthUm\":1.00e2");
    CHECK(writeBytes(savedInput.front(),alternate,error) && restored.matchesSavedSession(savedInput.front()));
    CHECK(restored.device(0)->reviewed && restored.device(0)->overrides.front().reason=="Stable accumulation plateau");
    CHECK(restored.review(0,{"Ci","C-V",0,1,"Check rising edge"},error));
    CHECK(!restored.matchesSavedSession(savedInput.front()));
    CHECK(restored.results[0].analysis.metrics.front().status=="Err" && !std::isfinite(restored.cohort(0)->geometry.ci));
    restored.reset(0,"Ci","C-V");
    CHECK(restored.results[0].analysis.metrics.front().status=="Auto" && std::abs(restored.cohort(0)->geometry.ci-2)<1e-12);
    CHECK(writeBytes(base+"/other.csv","VG,C\n0,4e-11\n1,4e-11\n2,4e-11\n3,4e-11\n",error));
    savedInput={base+"/other.csv"};
    CHECK(restored.load(savedInput,error));
    CHECK(std::abs(restored.cohort(0)->geometry.ci-3)<1e-12);
    CHECK(restored.applyCi(0,error));
    CHECK(std::abs(restored.cohort(0)->geometry.ci-2)<1e-12);
    CHECK(fs::create_directory(dir/"session"));
    CHECK(restored.save(base+"/session/linked.paramex",error));
    savedInput={base+"/session/linked.paramex"};
    CHECK(restored.load(savedInput,error));
    CHECK(std::abs(restored.cohort(0)->geometry.ci-2)<1e-12);
    CHECK(restored.review(0,{"Ci","C-V",0,1,"Rising edge"},error));
    CHECK(!std::isfinite(restored.cohort(0)->geometry.ci));
    CHECK(extract(inputs,base+"/out",error)==0);
    auto saved=readSession(read(base+"/out/session.paramex"),error);
    CHECK(error.empty());
    auto& dev=saved.cohorts[0].substrates[0].devices[0];
    CHECK(dev.files[0].sha256.size()==64);
    CHECK(dev.files[0].path=="../cap.csv" && dev.geometry.ciSource=="CV");
    CHECK(std::abs(dev.geometry.ci-2)<1e-12);
    CHECK(std::abs(saved.cohorts[0].geometry.ci-2)<1e-12);
    CHECK(readWorkbook(read(base+"/out/results.xlsx"),error).size()==3);
    CHECK(listFiles(base+"/out",error).size()==5);
    auto summaryBefore=read(base+"/out/Summary.csv");
    // Simulate an open results table after earlier output files have already been installed.
    CHECK(writeBytes(base+"/out/Diagnostics.csv","previous diagnostics",error));
    {
        std::ifstream lock(dir/"out"/"Results.csv",std::ios::binary);
        CHECK(lock.is_open());
        CHECK(!w.bundle(base+"/out",error) && error.find("Cannot rename")!=px::Text::npos);
    }
    error.clear();
    CHECK(read(base+"/out/Diagnostics.csv")=="previous diagnostics");
    CHECK(read(base+"/out/Summary.csv")==summaryBefore);
    inputs={base+"/out/session.paramex"};
    CHECK(extract(inputs,base+"/nested/verified",error)==0);
    CHECK(read(base+"/nested/verified/Results.csv").find("Reviewed,High-bias interval")!=px::Text::npos);
    CHECK(writeBytes(base+"/cap.csv","changed source bytes",error));
    inputs={base+"/out/session.paramex"};
    CHECK(extract(inputs,base+"/replay",error)==2);
    auto replay=readSession(read(base+"/replay/session.paramex"),error);
    CHECK(error.empty());
    CHECK(!std::isfinite(replay.cohorts[0].geometry.ci));
    CHECK(!std::isfinite(replay.cohorts[0].substrates[0].devices[0].geometry.ci));
    auto workbook=readWorkbook(read(base+"/replay/results.xlsx"),error);
    bool rejectedMobility=false;
    for (const auto& row:workbook.front().rows) if (row.size()>11 &&
        row[8]==Cell(px::Text("mu_sat"))) rejectedMobility=std::holds_alternative<std::monostate>(row[9]) &&
            row[11]==Cell(px::Text("Err"));
    CHECK(rejectedMobility);
    CHECK(read(base+"/replay/Diagnostics.csv").find("SHA-256 differs")!=px::Text::npos);
    CHECK(writeBytes(base+"/out/notes.txt","user notes",error));
    inputs={base+"/cap.csv"};
    CHECK(extract(inputs,base+"/out",error)==2);
    CHECK(read(base+"/out/notes.txt")=="user notes");
    inputs={base+"/missing.csv",base+"/cap.csv"};
    CHECK(extract(inputs,base+"/bad",error)==2);
    CHECK(readWorkbook(read(base+"/bad/results.xlsx"),error)[0].rows.size()==3);
    CHECK(extract({},base,error)==1 && !error.empty());
    fs::remove_all(dir);
}
