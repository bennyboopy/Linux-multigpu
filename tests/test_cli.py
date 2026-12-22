import json
import pathlib
import subprocess
import sys
import tempfile

exe = str(pathlib.Path(sys.argv[1]).resolve())
def run(*args, code=0):
    p = subprocess.run([exe, *args], capture_output=True, text=True)
    assert p.returncode == code, (p.returncode, p.stdout, p.stderr)
    return p.stdout
assert run("--version").strip() == "0.2.0"
run("--help")
run("scan", "--bad", code=2)
with tempfile.TemporaryDirectory() as directory:
    root = pathlib.Path(directory)
    bus = root / "bus"
    bus.mkdir()
    bridge = root / "devices" / "pci0000:00" / "0000:00:01.0"
    for n, bdf in enumerate(["0000:02:00.0", "0000:03:00.0", "0000:03:00.1"]):
        dev = bridge / bdf
        dev.mkdir(parents=True)
        (bus / bdf).symlink_to(dev)
        values = {"class": "0x030000" if n < 2 else "0x040300", "vendor": "0x1002",
                  "device": "0x73bf", "current_link_speed": "16.0 GT/s PCIe",
                  "current_link_width": "16" if n == 0 else "4",
                  "mem_info_vram_total": "17179869184", "mem_info_vram_used": "123" if n == 0 else "invalid"}
        for k, v in values.items(): (dev / k).write_text(v + "\n")
    report = json.loads(run("scan", "--fixture-pci", str(bus), "--json"))
    assert report["simulated"] and not report["physical_p2p_tested"]
    assert len(report["pci"]) == 2
    a, b = report["pci"]
    assert a["bdf"] == "0000:02:00.0" and a["vram_bytes"] == 17179869184
    assert a["vram_used_bytes"] == 123 and b["vram_used_bytes"] is None
    assert a["link"].endswith("x16") and b["link"].endswith("x4")
    assert a["max_link"] is None and a["driver"] is None
    assert report["topology_pairs"] == [{"a": a["bdf"], "b": b["bdf"], "common_pci_ancestor":"0000:00:01.0", "p2p_validated":False}]
    assert report["hip"]["status"] == "disabled" and not report["vulkan"]["devices"]
    assert "SIMULATED" in run("scan", "--fixture-pci", str(bus))
    run("scan", "--fixture-pci", str(root/"missing"), code=1)
    empty = root/"empty"; empty.mkdir()
    assert not json.loads(run("scan","--fixture-pci",str(empty),"--json"))["pci"]
print("CLI fixture assertions passed")
