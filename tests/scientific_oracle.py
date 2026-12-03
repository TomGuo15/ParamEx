"""Run the release CLI against independent references in the device-processing environment.

From the repository root, pass an output folder for generated QA evidence:
    python tests/scientific_oracle.py obj/stage3-oracle
"""

import argparse
import csv
import json
import math
import subprocess
from collections import defaultdict
from pathlib import Path
from zipfile import ZipFile

from device_processing.contact.numerics import fit_tlm
from device_processing.dielectric.numerics import specific_capacitance_nf_per_cm2
from device_processing.fet.numerics import (
    extract_mu_lin, extract_output_curve, extract_ss_mv_dec, extract_vt_mu,
)
from device_processing.statistics import metric_summary
import numpy as np
from openpyxl import Workbook, load_workbook


def close(actual, expected, label=""):
    assert isinstance(actual, (float, int)), (label, actual, expected)
    assert math.isclose(actual, expected, rel_tol=2e-9, abs_tol=2e-13), (label, actual, expected)


def easyexpert(path, *blocks):
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        for title, parameters, header, rows in blocks:
            writer.writerow(("SetupTitle", title))
            writer.writerows(("SetupParameters", *item) for item in parameters.items())
            writer.writerow(("DataName", *header))
            writer.writerows(("DataValue", *row) for row in rows)


def fixture(root):
    devices = defaultdict(list)
    saturation = {}
    gate = np.arange(6, -10.25, -.25)
    for index, (shift, coefficient) in enumerate(((.25, 1e-7), (.5, 1.7e-7), (.75, 2.4e-7)), 1):
        name = f"Sat {index}"
        branches = {}
        pieces = []
        for branch, voltage, delta in (("Forward", gate, 0), ("Reverse", gate[::-1], .5)):
            if index == 2 and branch == "Reverse":
                continue
            if index == 2:
                voltage = voltage[::-1]
            drive = -voltage - shift - delta
            current = np.where(drive < 1, 10. ** (drive - 1), drive ** 2) * coefficient
            current *= np.where(voltage > 4.5, 1 + .09 * (-1.) ** np.arange(voltage.size), 1)
            leakage = np.full(voltage.size, 1e-11)
            pieces.extend(zip(voltage, -current, leakage))
            branches[branch] = voltage, current, leakage
        path = root / f"sat{index}.csv"
        easyexpert(path, (name, {"VDS": -20}, ("VG [V]", "ID [A]", "IG [A]"), pieces))
        devices["Devices"].append({"name": name, "files": [{"path": path.name}]})
        saturation[name] = branches

    # Known thresholds in all four sign/quadrant combinations, plus a low-voltage
    # device, an unlabelled two-column sweep and a noisy double ramp.
    for name, start, stop, threshold, bias, count in (
        ("N enhancement", -4, 14, 2.5, 15, 91), ("N depletion", -12, 8, -4.5, 10, 101),
        ("P enhancement", 6, -14, -2, -20, 101), ("P depletion", 8, -12, 3.5, -15, 101),
        ("Low voltage", .2, -1.5, -.5, -1, 86), ("Plain", 6, -14, -2, None, 101),
        ("Dense", 6, -14, -2, -20, 150),
    ):
        voltage = np.linspace(start, stop, count)
        sign = np.sign(stop - start)
        drive = sign * (voltage - threshold)
        knee, swing = (.1, .075) if name == "Low voltage" else (1., 1.)
        amps = 1e-7 * np.where(drive < knee, knee**2 * 10.**((drive - knee) / swing), drive**2)
        if name == "Low voltage":
            amps = np.maximum(amps, 1e-9 * 10.**(-.35 / swing))
        if name == "Dense":
            rng = np.random.default_rng(470)
            amps = np.maximum(amps, 1e-13) * np.where(drive >= knee, 1 + rng.normal(0, .02, count), 1.)
        branches = {"Forward": (voltage, amps, None)}
        if name in ("Plain", "Dense"):
            branches["Reverse"] = voltage[::-1], amps[::-1], None
        rows = [(v, sign*i) for x, y, _ in branches.values() for v, i in zip(x, y)]
        path = root / (name + ".csv")
        if bias is None:
            with path.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(("Vg", "Id"))
                writer.writerows(rows)
        else:
            easyexpert(path, (name, {"VDS": bias}, ("VG", "ID"), rows))
        devices["Devices"].append({"name": name, "files": [{"path": path.name}]})
        saturation[name] = branches

    workbook = Workbook()
    cap = workbook.active
    cap.title = "Cap & bias"
    cap.append(["VG [V]", "C [pF]"])
    for voltage, value in zip(range(8), (1, 1, 2, 3, 4, 4, 4, 4)):
        cap.append([voltage, value])
    cf = workbook.create_sheet("Frequency")
    for row in (("F [kHz]", "C [pF]"), (10, 3), (.1, 5)):
        cf.append(row)
    lin = workbook.create_sheet("List(2)")
    lin.append(["VG [V]", "ID [A]", "IG [A]"])
    vg = np.arange(0, 10.25, .25)
    current = np.where(vg < 2.25, 1e-7 * 10. ** (vg - 2.25), 2e-6 * (vg - 2.05))
    for row in zip(vg, current, np.full(vg.size, 1e-13)):
        lin.append(row)
    setup = workbook.create_sheet("Setup(2)")
    setup.append(["Measurement.Bias.Source", .1, 0, 0])
    setup.append(["Channel.VName", "vd", "vs", "vg"])
    broken = workbook.create_sheet("Ambiguous")
    broken.append(["VG", "gatev", "ID"])
    broken.append([0, 1, 2])
    path = root / "mixed.xlsx"
    workbook.save(path)
    devices["Devices"].append({"name": "Workbook", "files": [{"path": path.name}]})

    vd = np.linspace(0, 1, 41)
    output = {}
    blocks = []
    for step in (1, 2, 3):
        low = vd * 1e-3 if step != 2 else vd ** 4 * .1
        current_out = step * np.where(vd <= .25, low, 2e-4 + 2e-5 * vd)
        blocks.append((f"Output {step}", {"VGS": -step}, ("VD [V]", "ID [A]"), zip(-vd, -current_out)))
        output[step] = -vd, current_out
    path = root / "output.csv"
    easyexpert(path, *blocks)
    devices["Devices"][0]["files"].append({"path": path.name})

    lengths = np.array([10, 20, 40, 80])
    for substrate, gates in (("Gated", (2, 4, 6, 8)), ("Ohmic", (0,))):
        for length in lengths:
            header = ("VD", "ID", "IS")
            rows = []
            for voltage in gates:
                resistance = 2000 + length / 100 * 2e5 / (voltage or 1)
                for drain in (.05, .1, .15, .2, .3):
                    row = [drain, 1.1 * drain / resistance, -drain / resistance]
                    rows.append(row if not voltage else [voltage, *row])
            path = root / f"{substrate}-L{length}.csv"
            easyexpert(path, (substrate + " TLM", {}, (("VG",) if gates[0] else ()) + header, rows))
            devices[substrate].append({
                "name": f"L{length}", "geometry": {"lengthUm": int(length)}, "files": [{"path": path.name}],
            })

    path = root / "reject.csv"
    flat = [(v, -1e-9 if v != 1 else "NaN", 1e-12) for v in np.r_[gate, gate[::-1]]]
    kink_gate = gate[::2]
    drive = -kink_gate
    kink = np.where(drive < 1, 1e-7 * 10. ** (drive - 1), 1e-7 * drive ** 2)
    kink = np.where(drive > 7, 1e-7 * (7 + 2 * (drive - 7)) ** 2, kink)
    kink_rows = list(zip(kink_gate, -kink, np.full(kink.size, 1e-5)))
    easyexpert(
        path,
        ("Flat", {"VDS": -20}, ("VG", "ID", "IG"), flat),
        ("Kink", {"VDS": -20}, ("VG", "ID", "IG"), kink_rows),
        ("Kink Auto", {"VDS": -20}, ("VG", "ID", "IG"), kink_rows),
    )
    devices["Rejected"].append({
        "name": "Rejected",
        "files": [{"path": path.name}, {"path": "missing.csv"}],
        "overrides": [{"metric": "VT", "branch": "Forward", "xMin": -10, "xMax": -4,
                       "reason": "Check contact-induced kink", "source": path.name, "sweep": "Kink"}],
    })
    path = root / "cohort.paramex"
    path.write_text(json.dumps({"version": 2, "cohorts": [{
        "name": "Oracle", "geometry": {"widthUm": 100, "lengthUm": 10, "areaCm2": .0001},
        "substrates": [{"name": name, "devices": rows} for name, rows in devices.items()],
    }]}), encoding="utf-8")
    return path, saturation, vg, current, output, lengths, (kink_gate, kink)


def read_csv(path):
    with path.open(encoding="utf-8", newline="") as stream:
        return list(csv.reader(stream))


def audit_tables(out):
    path = out / "results.xlsx"
    with ZipFile(path) as archive:
        assert archive.testzip() is None
        assert {"[Content_Types].xml", "xl/workbook.xml", "xl/worksheets/sheet2.xml"} <= set(archive.namelist())
    workbook = load_workbook(path, read_only=True, data_only=True)
    assert workbook.sheetnames == ["Results", "Summary", "Diagnostics"]
    for name in workbook.sheetnames:
        cells = list(workbook[name].iter_rows())
        rows = read_csv(out / f"{name}.csv")
        assert len(rows) == len(cells)
        for csv_row, xlsx_row in zip(rows, cells):
            assert all(not field for field in csv_row[len(xlsx_row):])
            for field, cell in zip(csv_row, xlsx_row):
                if isinstance(cell.value, (float, int)):
                    assert cell.data_type == "n" and cell.value == float(field)
                else:
                    assert field == (cell.value or "") and " ± " not in field
    results, summary, diagnostics = [
        list(workbook[name].values) for name in ("Results", "Summary", "Diagnostics")
    ]
    workbook.close()
    return (
        [dict(zip(results[0], row)) for row in results[1:]], summary,
        [dict(zip(diagnostics[0], row)) for row in diagnostics[1:]],
    )


def audit_physics(results, summary, diagnostics, saturation, vg, current, output, lengths, kink_data):
    def row(device, branch, metric, substrate=None, sweep=None):
        matches = [r for r in results if (r["Device"], r["Branch"], r["Metric"]) == (device, branch, metric)
                   and (substrate is None or r["Substrate"] == substrate) and (sweep is None or r["Sweep"] == sweep)]
        assert len(matches) == 1, (device, branch, metric, matches)
        return matches[0]

    def native(record):
        unit = record["Unit"] or ""
        scale = {"p": 1e-12, "n": 1e-9, "µ": 1e-6, "m": 1e-3}.get(unit[:1], 1)
        return record["Value"] * scale if len(unit) == 2 and unit[-1] in "AS" else record["Value"]

    ci = float(specific_capacitance_nf_per_cm2(np.array([4e-12]), .0001)[0])
    close(row("Workbook", "C-V", "Ci")["Value"], ci, "C-V plateau")
    close(row("Workbook", "C-f", "Ci")["Value"], ci, "descending C-f interpolation")
    for device, branches in saturation.items():
        for branch, (voltage, amps, leakage) in branches.items():
            vt = row(device, branch, "VT")
            bounds = vt["xMin"], vt["xMax"]
            vt_ref, mobility, slope, _ = extract_vt_mu(voltage, amps, bounds, cox_f_per_cm2=ci * 1e-9,
                                                      aspect_ratio=10)
            for key, value in (("VT", vt_ref), ("mu_sat", mobility), ("K", slope ** 2)):
                close(native(row(device, branch, key)), value, (device, branch, key))
            if device == "Dense":
                assert vt["Points"] >= 20 and vt["R²"] > .995, vt
            if device in ("N enhancement", "N depletion", "P enhancement", "P depletion", "Low voltage", "Plain"):
                expected = {"N enhancement": 2.5, "N depletion": -4.5, "P enhancement": -2.,
                            "P depletion": 3.5, "Low voltage": -.5, "Plain": -2.}
                close(vt["Value"], expected[device], device)
            ss = row(device, branch, "SS")
            bounds = ss["xMin"], ss["xMax"]
            inside = (voltage >= bounds[0]) & (voltage <= bounds[1])
            if leakage is not None:
                assert np.all(amps[inside] >= 3 * leakage[inside])
            if device == "Low voltage":
                close(ss["Value"], 75.)
                assert bounds[1] - bounds[0] <= .35
            if device == "Plain":
                above_floor = voltage[amps >= 3 * amps.min()]
                close(row(device, branch, "Von")["Value"], above_floor[0 if branch == "Forward" else -1])
            close(ss["Value"], extract_ss_mv_dec(voltage, amps, bounds, 4), (device, branch, "SS"))
            close(row(device, branch, "direction")["Value"], np.sign(voltage[-1] - voltage[0]))
        if len(branches) == 2:
            close(row(device, "Pair", "DeltaVT")["Value"], 0. if device in ("Plain", "Dense") else -.5, device)
    linear = row("Workbook", "Forward", "mu_lin")
    gm, mu, slope, intercept = extract_mu_lin(vg, current, (linear["xMin"], linear["xMax"]),
                                             cox_f_per_cm2=ci * 1e-9, aspect_ratio=10, vds_v=.1)
    close(linear["Value"], mu)
    close(native(row("Workbook", "Forward", "gm_max")), gm)
    close(row("Workbook", "Forward", "VT")["Value"], -intercept / slope - .05)
    assert not any(r["Metric"] == ("mu_lin" if r["Device"] in saturation else "mu_sat")
                   and (r["Device"] in saturation or r["Device"] == "Workbook") for r in results)

    for step, (drain, amps) in output.items():
        branch = f"VGS={-step} V"
        ref = extract_output_curve(drain, amps, sat_vds_min=.7, min_points=3)
        for key, expected in (("gds", ref["g_ds_sat_s"]), ("ro", 1 / abs(ref["g_ds_sat_s"])),
                              ("VA", ref["early_v"]), ("lambda", ref["lambda_per_v"]), ("Ron", ref["r_on_ohm"])):
            close(native(row("Sat 1", branch, key)), expected, (branch, key))
        low = row("Sat 1", branch, "g_ohmic")
        assert low["Status"] == ("Warn" if step == 2 else "Auto")

    for substrate, gate_values in (("Gated", (2, 4, 6, 8)), ("Ohmic", (0,))):
        for gate in gate_values:
            branch = f"VGS={gate} V" if gate else "Ohmic"
            reference = fit_tlm(lengths / 1000, 2000 + lengths / 100 * 2e5 / (gate or 1), .1)
            group = next(r["Device"] for r in results if r["Substrate"] == substrate and r["Metric"] == "Rsh")
            for key, expected in (("Rsh", reference.sheet_resistance_ohm_per_square),
                                  ("RcW", reference.end_contact_resistance_ohm * .01),
                                  ("LT", reference.transfer_length_mm * 1000), ("2Rc", reference.intercept_ohm)):
                fitted = row(group, branch, key, substrate)
                close(fitted["Value"], expected, (branch, key))
                assert fitted["Points"] == 4
            if gate:
                close(row(group, branch, "mu0", substrate)["Value"], 1 / (2e5 * ci * 1e-9))

    auto = row("Rejected", "Forward", "VT", sweep="Kink Auto")
    assert auto["Status"] == "Auto" and (auto["xMin"] >= -7 or auto["xMax"] <= -7), auto
    kink = row("Rejected", "Forward", "VT", sweep="Kink")
    assert kink["Status"] == "Reviewed" and "[kink:" in kink["Reason"], kink
    vt, mu, _, _ = extract_vt_mu(*kink_data, (-10, -4), cox_f_per_cm2=ci * 1e-9, aspect_ratio=10)
    close(kink["Value"], vt, "manual kink VT")
    close(row("Rejected", "Forward", "mu_sat", sweep="Kink")["Value"], mu, "manual kink mobility")
    assert row("Rejected", "Pair", "DeltaVT", sweep="Flat")["Status"] == "Err"
    assert row("Rejected", "Forward", "SS", sweep="Kink")["Status"] == "Err"
    for reason in ("Ambiguous", "invalid transfer", "Cannot open"):
        assert any(reason.lower() in r["Diagnostic"].lower() for r in diagnostics), (reason, diagnostics)
    for key, variant in (("VT", ""), ("Von", ""), ("DeltaVT", ""), ("mu_sat", "CoV (%)"),
                         ("SS", "CoV (%)"), ("Ioff", "GSD"), ("Ion/Ioff", "GSD")):
        columns = {stat: i for i, (quantity, stat) in enumerate(zip(*summary[:2]))
                   if quantity == key or quantity and quantity.startswith(key + " (")}
        assert set(columns) == {"Mean", "SD", "n", "n_rejected"} | ({variant} if variant else set()), (key, columns)
        branch = "Pair" if key == "DeltaVT" else "Forward"
        group = next(r for r in summary[2:] if r[:4] == ("Oracle", "Transfer", "VDS=-20 V", branch))
        per_device = defaultdict(list)
        for r in results:
            if r["Metric"] == key and r["Condition"] == "VDS=-20 V" and r["Branch"] == branch:
                values = per_device[r["Substrate"], r["Device"]]
                if r["Status"] != "Err" and r["Value"] is not None:
                    values.append(r["Value"])
        reference = metric_summary([float(np.mean(values)) for values in per_device.values() if values],
                                   cov=variant == "CoV (%)", gsd=variant == "GSD")
        reference["n_rejected"] = sum(not values for values in per_device.values())
        for stat, i in columns.items():
            value = reference["CoV"] * 100 if stat == "CoV (%)" else reference[stat]
            close(group[i], value, (key, stat))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--exe", type=Path, default=Path("dist/ParamEx.exe"))
    args = parser.parse_args()
    root = args.output.resolve() / "courbes 曲線"
    root.mkdir(parents=True, exist_ok=True)
    session, *data = fixture(root)
    out = root / "bundle"
    command = [args.exe.resolve(), "--extract"]
    run = subprocess.run([*command, session, "--out", out], capture_output=True, timeout=90)
    assert run.returncode == 2 and b"Diagnostics.csv" in run.stderr and b"Published " in run.stdout, run
    cap = root / "capacité 測定.csv"
    easyexpert(cap, ("C-V", {"Area [mm²]": .01}, ("VG", "C [pF]"), [(i, 4) for i in range(5)]))
    healthy = root / "résultats 健全"
    run = subprocess.run([*command, cap, "--out", healthy], capture_output=True, timeout=90)
    assert run.returncode == 0 and not run.stderr and b"Published 1 " in run.stdout, run
    saved = json.loads((healthy / "session.paramex").read_text(encoding="utf-8"))
    files = saved["cohorts"][0]["substrates"][0]["devices"][0]["files"]
    assert files[0]["path"] == f"../{cap.name}", files
    run = subprocess.run([*command, healthy / "session.paramex", "--out", root / "relecture 再開"],
                         capture_output=True, timeout=90)
    assert run.returncode == 0 and not run.stderr and b"Published 1 " in run.stdout, run
    audit_physics(*audit_tables(out), *data)
    # CLI fallback through the session alias; audit the raw two-column file
    # again on exactly the window exported by the linear-regime selector.
    fallback = root / "fallback.paramex"
    fallback.write_text(json.dumps({"version": 2, "fallbackVds": .1, "cohorts": [{
        "name": "Fallback", "geometry": {"widthUm": 100, "lengthUm": 10, "ci": 40},
        "substrates": [{"name": "S", "devices": [{"name": "Plain", "files": [{"path": "Plain.csv"}]}]}],
    }]}), encoding="utf-8")
    linear_out = root / "fallback"
    run = subprocess.run([*command, fallback, "--out", linear_out], capture_output=True, timeout=90)
    assert run.returncode == 0, run
    linear_rows, _, _ = audit_tables(linear_out)
    for branch, (voltage, amps, _) in data[0]["Plain"].items():
        metrics = {r["Metric"]: r for r in linear_rows if r["Branch"] == branch}
        fit = metrics["mu_lin"]
        assert fit["Condition"].startswith("Fallback VDS=")
        gm, mu, _, _ = extract_mu_lin(voltage, amps, (fit["xMin"], fit["xMax"]), cox_f_per_cm2=40e-9,
                                      aspect_ratio=10, vds_v=.1, min_points=3)
        close(fit["Value"], mu, "fallback mobility")
        gm_row = metrics["gm_max"]
        close(gm_row["Value"] * {"µS": 1e-6, "nS": 1e-9, "S": 1.}[gm_row["Unit"]], gm, "fallback gm")
    print("PASS Independent Transfer, Output, TLM, dielectric, statistics and CSV/OpenXML checks")
    print("PASS Unicode --extract input, output and saved-session replay")


if __name__ == "__main__":
    main()
