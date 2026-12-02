#include "test.h"
#include "core/numeric.h"
#include "core/utf.h"
#include "io/session.h"
#include "platform/fingerprint.h"
#include <cmath>
using namespace px;

namespace {
struct Tracked {
    static inline int living = 0;
    int value;
    explicit Tracked(int v) : value(v) { ++living; }
    Tracked(const Tracked& other) : Tracked(other.value) {}
    Tracked(Tracked&& other) noexcept : Tracked(std::exchange(other.value,-1)) {}
    Tracked& operator=(Tracked&& other) noexcept {
        value = other.value;
        other.value = -1;
        return *this;
    }
    ~Tracked() { --living; }
};
void test_storage() {
    std::string expected(40,'x');
    expected[20] = '\0';
    Text value(expected);
    value.append(std::string_view(value).substr(12,23)); // Overlapping data survives a capacity increase.
    expected += expected.substr(12,23);
    CHECK(std::string_view(value) == expected && value.c_str()[value.size()] == '\0');
    value.assign(std::string_view(value).substr(19,4));
    Text moved = std::move(value);
    CHECK(std::string_view(moved) == expected.substr(19,4) && value.empty() && *value.c_str() == '\0');
    value.push_back('z');
    CHECK(value == "z" && moved.size() == 4);

    {
        Vector<Tracked> rows;
        rows.emplace_back(7);
        rows.push_back(rows.front());
        rows.front().value = 3;
        rows.insert(rows.begin()+1,rows.back());
        rows.erase(rows.begin(),rows.begin());
        CHECK(Tracked::living == 3 && rows[0].value == 3 && rows[1].value == 7 && rows[2].value == 7);
        Vector<Tracked> copy = rows;
        rows.erase(rows.begin(),rows.begin()+2);
        auto transferred = std::move(copy);
        CHECK(Tracked::living == 4 && copy.empty() && transferred.front().value == 3 && rows.front().value == 7);
        rows.clear();
        CHECK(Tracked::living == 3);
    }
    CHECK(Tracked::living == 0);
}
}

void test_core() {
    test_storage();
    px::Text error;
    double d=0;
    CHECK(parseNumber("  +1.2345678901234567 \n",d) && d==1.2345678901234567);
    CHECK(parseNumber(number(d),d) && d==1.2345678901234567);
    CHECK(!parseNumber("1,5",d) && !parseNumber("nan",d) && !parseNumber("1e309",d));
    px::Vector<Point> xy={{1,3},{2,5},{3,7}};
    auto fit=regress(xy);
    CHECK(fit.slope==2 && fit.intercept==1 && fit.r2==1 && fit.variance==0);
    CHECK(std::abs(regress(xy,true).slope-34.0/14)<1e-12);
    CHECK(quantile({2,0,3,1},0.25)==0.75 && quantile({2,0,3,1},0.75)==2.25);
    CHECK(utf8(utf16("試料 µ Φ 🧪",error),error)=="試料 µ Φ 🧪");
    CHECK(utf16("\xed\xa0\x80",error).empty() && error==invalidUnicode);
    CHECK(utf8(std::u16string(1,char16_t(0xd800)),error).empty() && error==invalidUnicode);
    auto unicodeJson=parseJson("{\"key\":[null,true,false,\"\\uD83E\\uDDEA\"]}",error);
    CHECK(unicodeJson.find("key") && unicodeJson.find("key")->children.at(3).text=="🧪");
    for (auto bad:{"01","1e","1e999","[1,]","{\"x\":1,\"x\":2}","\"\\ud800\"","{} tail"}) {
        CHECK(parseJson(bad,error).kind==Json::Null && !error.empty());
    }
    error.clear();
    CHECK(sha256("abc",error)=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}
void test_session() {
    px::Text error;
    auto s=readSession(R"({"version":2,"future":true,"cohorts":[{"name":"C","geometry":{"widthUm":100,"ci":8.0625,"ciSource":"Manual"},"substrates":[{"name":"S","devices":[{"name":"D","geometry":{"lengthUm":10},"files":[{"path":"a.csv","futureFile":3}],"overrides":[{"metric":"VT","branch":"Forward","xMin":-10,"xMax":-2,"reason":"Exclude contact kink"}]}]}]}]})",error);
    auto encoded=writeSession(s,error);
    auto copy=readSession(encoded,error);
    CHECK(writeSession(copy,error)==encoded);
    const auto& cohort=copy.cohorts.at(0);
    const auto& dev=cohort.substrates.at(0).devices.at(0);
    auto futureFile=parseJson("{"+dev.files[0].extra+"}",error);
    CHECK(futureFile.find("futureFile")->scalar==3 && parseJson(encoded,error).find("future")->kind==Json::True);
    auto geometry=inheritGeometry(cohort.geometry,dev.geometry);
    CHECK(geometry.lengthUm==10 && geometry.ci==8.0625 && geometry.widthUm==100);
    CHECK(dev.overrides[0].reason=="Exclude contact kink");
    auto rejectPath=[](const px::Text&,const void*,px::Text& why) -> px::Text {
        why="Path conversion failed";
        return {};
    };
    CHECK(writeSession(s,error,rejectPath).empty() && error=="Path conversion failed");
    CHECK(readSession(R"({"cohorts":false})",error).cohorts.empty() && error=="Unexpected JSON value type for field cohorts");
    s.cohorts.at(0).substrates.at(0).devices.at(0).overrides.at(0).reason="  ";
    CHECK(writeSession(s,error).empty() && error.find("reason")!=error.npos);
    auto nested=readSession(R"({"cohorts":[{"name":"A","substrates":[{"name":"S","devices":[{"name":"D","files":[],"geometry":{"future":{"":[null,"☃"]}}},{"name":"E","files":[]}]}]},{"name":"B","substrates":[{"name":"S","devices":[{"name":"D","files":[]}]}]}]})",error);
    auto fromNested=readSession(writeSession(nested,error),error);
    CHECK(fromNested.cohorts.size()==2 && fromNested.cohorts[0].substrates[0].devices.size()==2);
    CHECK(fromNested.cohorts[0].substrates[0].devices[0].geometry.extra=="\"future\":{\"\":[null,\"☃\"]}");
    for (auto duplicate : {
        R"({"cohorts":[{"name":"A","substrates":[]},{"name":"A","substrates":[]}]})",
        R"({"cohorts":[{"name":"C","substrates":[{"name":"A","devices":[]},{"name":"A","devices":[]}]}]})",
        R"({"cohorts":[{"name":"C","substrates":[{"name":"S","devices":[{"name":"A","files":[]},{"name":"A","files":[]}]}]}]})"
    }) {
        CHECK(readSession(duplicate,error).cohorts.empty() && error.starts_with("Duplicate session name"));
    }
}
