#include "test.h"
#include "core/zip.h"
#include "core/numeric.h"
#include "io/measurement.h"
#include "io/workbook.h"
#include <cmath>

namespace {
px::Text hexBytes(std::string_view hex) {
    auto digit = [](char c) { return c <= '9' ? c-'0' : c-'A'+10; };
    px::Text bytes;
    for (size_t i = 0; i < hex.size(); i += 2) bytes += char(digit(hex[i])*16+digit(hex[i+1]));
    return bytes;
}
}

void test_io() {
    using namespace px;
    px::Text error;
    // Independent DEFLATE encodings produced by System.IO.Compression for synthetic sequences.
    auto packed = hexBytes(
        "504B03041400000008000000212A342A6E5A070000000C0000000500000066697865644B4C4A4E842100"
        "504B03041400000008000000212A1B0C6DCBDC000000B10300000700000064796E616D696365D34B1283300C03D0B341"
        "294D532867D0FD2FD1114E6C69BA8164C3933F600156000F00D8F8C0F37E628F175EE38D360F78E709BD8EF8C819875E"
        "70E20B5C0016DE080E72A2C9162CB4E2C67B00463888815C80839C68B2050BADB8F11E80117AD47B97497090134DB660"
        "A11537DE0330428B7A7B35787436D0640B165A71E33D0023EC516FAB06779F6A0E74C2422B6EBC0760842DEADDABC1CDA"
        "7DAFFD74976E9948F09EF0118618D7AEF32A3C1A3B373AA39D05A27D925DD655B650DC00857D47B97190D1E9D9D53CD"
        "81D63AC92EE92EDB2ADBCF84832EEBBD7E504B010214001400000008000000212A342A6E5A070000000C00000005000000"
        "00000000000000000000000000006669786564504B010214001400000008000000212A1B0C6DCBDC000000B10300000700"
        "0000000000000000000000002A00000064796E616D6963504B05060000000002000200680000002B0100000000");
    auto files = readZip(packed,error);
    CHECK(files.at("fixed") == "abcabcabcabc");
    px::Text sequence;
    for (int i = 0; i < 120; ++i) {
        sequence += Text(i%13+1,'a');
        sequence += char('A'+i%15);
    }
    CHECK(files.at("dynamic") == sequence);
    auto invalidBlock = packed;
    invalidBlock[35] = char(7); // Reserved DEFLATE block kind in the first entry.
    CHECK(readZip(invalidBlock,error).empty() && error == "Invalid or unsupported ZIP/DEFLATE data");
    CHECK(readZip(std::string_view(packed).substr(0,40),error).empty() && !error.empty());
    packed = writeZip(files,error);
    CHECK(readZip(packed,error) == files);
    auto payload = packed.find(sequence);
    CHECK(payload != packed.npos);
    packed[payload] ^= 1;
    CHECK(readZip(packed,error).empty() && error.find("CRC")!=error.npos);

    const auto quotedTitle = readMeasurement("sweep.txt",
        "SetupTitle\t\"sample,,,,,,,,,,,,,,,,,,,\"\nDataName\tVG\tID\nDataValue\t0\t1e-9\n",error);
    CHECK(error.empty() && quotedTitle.size() == 1 && quotedTitle[0].get(Role::ID)->front() == 1e-9);

    const auto blocks = readMeasurement("cohort/L50/dev.csv",
        "\xef\xbb\xbfSetupTitle,\"run, \"\"one\"\"\"\r\n"
        "SetupParameters,Measurement.Bias.Source,0.25,0,0\n"
        "SetupParameters,Channel.VName,Vd,Vs,Vg\nSetupParameters,VGS_step,2\n"
        "SetupParameters,Frequency,1e6\nSetupParameters,IntegrationTime,20ms\nTimestamp,2026-01-01\n"
        "DataName,V_G [V],DrainI (µA),Is [A],IG [nA]\n"
        "DataValue,1,2,3,4\nDataValue,2,NaN,4,5\n"
        "SetupTitle,second\nMeasurement.Bias,VDS,-2\nDataName,F [kHz],Cp [pF],G [S]\nDataValue,2,3,4\n",error);
    CHECK(blocks.size() == 2 && blocks[0].name == "run, \"one\"");
    CHECK(blocks[0].meta.at("VDS") == "0.25" && blocks[0].meta.at("VGS_step") == "2");
    CHECK(blocks[0].meta.at("integration_time") == "20ms" && blocks[0].meta.at("timestamp") == "2026-01-01");
    CHECK(blocks[0].meta.at("frequency_Hz") == "1e6" && blocks[0].meta.at("L_um") == "50");
    CHECK(blocks[0].get(Role::VG)->at(1) == 2 && blocks[0].get(Role::ID)->at(0) == 2e-6);
    CHECK(std::isnan(blocks[0].get(Role::ID)->at(1)) && blocks[0].diagnostics.size() == 2);
    CHECK(blocks[0].diagnostics.back() == "L inferred from path");
    CHECK(blocks[1].meta.at("VDS") == "-2" && !blocks[1].meta.contains("frequency_Hz"));
    CHECK(blocks[1].get(Role::F)->at(0) == 2000 && blocks[1].get(Role::C)->at(0) == 3e-12);
    const auto currents = readMeasurement("曲線.csv",
        "Vg,ID [kA],IG\n0,NaN,1e-12\n1,+inf,1e-12\n2,-inf,1e-12\n3,1e308,1e-12\n4,0,1e-12\n5,-1e-9,1e-12\n",error);
    CHECK(error.empty() && currents.size() == 1);
    const auto& amps = *currents.front().get(Role::ID);
    CHECK(amps.size() == 6 && amps[4] == 0 && amps[5] == -1e-9*1000.);
    for (size_t i = 0; i < 4; ++i) CHECK(std::isnan(amps[i]));
    CHECK(currents.front().diagnostics.size() == 1 &&
          currents.front().diagnostics.front() == "ID [kA]: 4 missing or non-finite value(s), first at row 2");
    px::Text realistic = "SetupTitle,IdVg\nPrimitiveTest,Classic\n"
        "TestParameter, Channel.VName, VG, VD, VS\nTestParameter, Measurement.Bias.Source, 0, -20, 0\n"
        "MetaData,Timestamp,2026-01-01\nMetaData,Width,5furlongs\nAnalysisSetup,Default\n"
        "Dimension1,501\nDimension2,1\nDataName,VG,ID,IG\n";
    for (int i = 0; i < 501; ++i) realistic += "DataValue,1,1e-6,\n";
    auto instrument = readMeasurement("waferA/3/IdVg.csv",realistic,error);
    CHECK(instrument.size() == 1 && error.empty());
    const auto& run = instrument.front();
    CHECK(run.meta.at("VDS") == "-20" && run.meta.at("VGS") == "0");
    CHECK(run.meta.at("timestamp") == "2026-01-01" && run.meta.at("W_um") == "5 furlongs");
    CHECK(!run.meta.contains("L_um") && !run.meta.contains("PrimitiveTest") && !run.meta.contains("Dimension1"));
    CHECK(run.get(Role::IG)->size() == 501 && std::isnan(run.get(Role::IG)->back()));
    CHECK(run.diagnostics.size() == 1 && run.diagnostics.front() == "IG: 501 missing or non-finite value(s), first at row 11");
    px::Text preamble;
    for (size_t i = 0; i < 199; ++i) preamble += "comment\n";
    const auto text = preamble + "Vd\tID [A]\n0.2\t1e-7\n";
    auto scanned = readMeasurement("scan_20um.tsv",text,error);
    CHECK(scanned.size() == 1 && scanned[0].meta.at("L_um") == "20");
    CHECK(readMeasurement("late.tsv","comment\n"+text,error).empty() && error.find("200")!=error.npos);
    CHECK(readMeasurement("amb.csv","Vg,V_G [V],Id\n0,1,2",error).empty() && error.find("V_G [V]")!=error.npos);
    CHECK(readMeasurement("broken.csv","Vg,Id\n1,\"bad",error).empty() && error == "Unterminated quoted cell");
    auto mixedHeaders = readMeasurement("headers.csv",
        "SetupTitle,Run\nDataName,VG,ID [kg]\nDataValue,1,2\nDataName,VG,ID\nDataValue,2,3",error);
    CHECK(error.empty() && mixedHeaders.size()==2 && mixedHeaders[0].columns.empty());
    CHECK(mixedHeaders[0].diagnostics.size()==1 && mixedHeaders[0].diagnostics[0]=="Unsupported unit in column ID [kg]");
    CHECK(mixedHeaders[1].get(Role::ID)->at(0)==3);
    const auto repeated = readMeasurement("multi.csv",
        "SetupTitle,Run\nSetupParameters,L [nm],5000\nSetupParameters,Frequency,4,kHz\n"
        "SetupParameters,Area [mm²],2\nSetupParameters,C_i [pF/mm²],123\n"
        "Measurement.Bias,VDS,250mV\nDataName,VD,ID\nDataValue,2,1\nDataName,VD,ID\nDataValue,3,1",error);
    CHECK(repeated[0].meta.at("L_um") == "5" && repeated[0].meta.at("frequency_Hz") == "4000");
    CHECK(repeated[0].meta.at("area_cm2") == "0.02");
    double ci;
    CHECK(parseNumber(repeated[0].meta.at("Ci"),ci) && std::abs(ci-12.3) < 1e-12);
    CHECK(repeated[1].meta.at("VDS") == "0.25" && repeated[0].name != repeated[1].name);
    CHECK(channelLengthFromPath("data/2025/run/sample.csv") != 2025);
    CHECK(channelLengthFromPath("waferA/3/IdVg.csv",true) == 3);
    CHECK(channelLengthFromPath("waferA/L50/3/IdVg.csv",true) == 50);
    CHECK(channelLengthFromPath("L_2.5") == 2.5 && channelLengthFromPath("sample-L=1.5.csv") == 1.5);

    const auto precise = std::nextafter(1.0,2.0);
    px::Vector<Sheet> book = {
        {"List(2)",{{"vg","abs_id","abs_is"},{1.,precise,-2.},{2.,{},-3.}}},
        {"Setup(2)",{{"Measurement.Bias.Source",0.5,0.,"0"},{"Channel.VName","vd","vs","vg"}}},
        {"Another & run",{{"freq_hz","c_f"},{1000.,2e-10}}},
        {"Broken",{{"Vg","gatev","Id"},{1.,2.,3.}}}
    };
    CHECK(writeWorkbook({{"X",{{missing}}}},error).empty() && error == "non-finite number");
    CHECK(writeWorkbook({{"Cell text",{{Text("caf\xe9")}}}},error).empty() && error == "invalid Unicode sequence");
    CHECK(readMeasurement("latin.csv","SetupTitle,caf\xe9\nDataName,VG,ID\nDataValue,1,2\n",error).empty() &&
          error == "invalid Unicode sequence");
    auto xlsx = writeWorkbook(book,error);
    auto roundTrip = readWorkbook(xlsx,error);
    CHECK(roundTrip.at(0).rows == book[0].rows && roundTrip.at(2).name == "Another & run");
    const Grid mixed={{Cell{},px::Text{},px::Text("0003.5000"),3.5,Cell{}},{Cell{}},{}};
    CHECK(readWorkbook(writeWorkbook({{"Cell types",mixed}},error),error).at(0).rows == mixed);
    auto sheets = readMeasurement("group/10/file.XLSX",xlsx,error);
    CHECK(sheets.size() == 3 && sheets[0].meta.at("VDS") == "0.5" && !sheets[0].meta.contains("L_um"));
    CHECK(sheets[0].get(Role::ID)->at(0) == precise && sheets[0].diagnostics.size() == 1);
    CHECK(sheets[1].get(Role::F)->at(0) == 1000 && sheets[2].diagnostics.at(0).find("Ambiguous") != px::Text::npos);

    // Workbook relationship IDs and physical sheet names need not follow each other.
    files = readZip(xlsx,error);
    auto& rel = files.at("xl/_rels/workbook.xml.rels");
    std::string relationships(rel.data(),rel.size());
    auto sheetTarget = relationships.find("worksheets/sheet1.xml");
    auto closing = relationships.find("</Relationships>");
    CHECK(sheetTarget < closing && closing != relationships.npos);
    relationships.insert(closing,"<Relationship Id='labels' Type='http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings' Target='sharedStrings.xml'/>");
    relationships.replace(sheetTarget,21,"/xl/worksheets/nonsequential.xml");
    rel = relationships;
    files.emplace("xl/sharedStrings.xml","<sst><si><r><t>V</t></r><r><t>&#x67;</t></r></si><si><t>ID</t></si></sst>");
    files.emplace("xl/worksheets/nonsequential.xml",
        "<worksheet><sheetData><row r='2'><c r='C2' t='s'><v>0</v></c><c r='D2' t='s'><v>1</v></c></row>"
        "<row r='3'><c r='C3'><v>8</v></c><c r='D3'><v>1e-9</v></c></row></sheetData></worksheet>");
    sheets = readMeasurement("test.xlsx",writeZip(files,error),error);
    CHECK(sheets[0].get(Role::VG)->at(0) == 8 && sheets[0].get(Role::ID)->at(0) == 1e-9);
    for (auto bad : {"<row><c><row/></c></row>", "<row r='bad'/>", "<row><c r='A1' t='s'><v>2</v></c></row>"}) {
        files.at("xl/worksheets/nonsequential.xml") = bad;
        const auto malformed = writeZip(files,error);
        CHECK(readWorkbook(malformed,error).empty() && error == "Malformed workbook XML");
    }
}
