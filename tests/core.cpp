#include "test.h"
#include "core/numeric.h"
#include "core/utf.h"
#include "io/session.h"
#include "platform/fingerprint.h"
#include <clocale>
#include <cmath>
#include <limits>
using namespace px;

void test_core() {
    px::Text error;
    double d=0;
    CHECK(parseNumber("  +1.2345678901234567 \n",d) && d==1.2345678901234567);
    CHECK(parseNumber(number(d),d) && d==1.2345678901234567);
    CHECK(!parseNumber("1,5",d) && !parseNumber("nan",d) && !parseNumber("1e309",d));
    CHECK(parseNumber("\t+.5E+1\r",d) && d==5);
    for (auto bad : {"+", "+-1", "++1", " + 1", "1e", "1.0px", "0x10", "0x1p2", "nan", "inf", "-inf",
                     "1e400", "1e-400", "-1e-999"}) {
        CHECK(!parseNumber(bad,d) && d==5);
    }
    CHECK(parseNumber("+1.25e-3",d) && d==.00125);
    CHECK(parseNumber("+.5",d) && d==.5);
    CHECK(parseNumber("1e-315",d) && d==1e-315 && std::fpclassify(d)==FP_SUBNORMAL);
    CHECK(parseNumber("1.7976931348623157e308",d) && d==std::numeric_limits<double>::max());
    auto roundTrip = [&](double v) {
        CHECK(parseNumber(number(v),d) && d==v && std::signbit(d)==std::signbit(v));
    };
    for (double v : {std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max(),
                     std::nextafter(1.,0.), std::nextafter(1.,2.), std::numeric_limits<double>::min(),
                     std::nextafter(std::numeric_limits<double>::min(),0.), 0.}) {
        roundTrip(v);
        roundTrip(-v);
    }
    for (int exponent = -323; exponent <= 308; ++exponent) {
        const double power = std::pow(10.,exponent);
        for (double v : {std::nextafter(power,0.), power, std::nextafter(power,INFINITY)}) {
            roundTrip(v);
            roundTrip(-v);
        }
    }
    const Text previousLocale = std::setlocale(LC_NUMERIC,nullptr);
    CHECK(std::setlocale(LC_NUMERIC,"German_Germany.1252"));
    CHECK(std::string_view(std::localeconv()->decimal_point)==",");
    CHECK(parseNumber("+12.5",d) && d==12.5 && !parseNumber("12,5",d));
    CHECK(number(d)=="12.5" && formatNumber(d,3)=="12.5");
    CHECK(std::setlocale(LC_NUMERIC,previousLocale.c_str()));
    CHECK(number(0.30000000000000004)=="0.30000000000000004");
    CHECK(number(0.0001)=="0.0001" && number(100000)=="100000");
    CHECK(formatNumber(12.3456,4)=="12.35");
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
