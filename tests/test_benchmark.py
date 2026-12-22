import json, os, pathlib, subprocess, sys
exe = pathlib.Path(sys.argv[1]).resolve()
lib = pathlib.Path(sys.argv[2]).resolve()
env = dict(os.environ, LD_LIBRARY_PATH=str(lib.parent))
def run(*args, code=0, extra=None):
    p = subprocess.run([str(exe), "bench", *args], env=dict(env, **(extra or {})), text=True, capture_output=True)
    assert p.returncode == code, (p.returncode, p.stderr, p.stdout)
    return json.loads(p.stdout) if p.stdout.startswith("{") else p.stdout
report = run("--sizes","1,4097","--iterations","3","--reverse","--json")
assert report["synthetic"] and not report["physical_route_verified"]
assert len(report["results"]) == 8
for r in report["results"]:
    if r["mode"] == "hip_peer" and r["src"] == 1:
        assert r["status"] == "skipped" and r["effective_GBps"] is None
    else:
        assert r["status"] == "ok" and r["integrity_pass"] and r["verified_iterations"] == 3
        assert r["average_us"] > 0 and r["effective_GBps"] > 0
        assert abs(r["effective_GBps"] - r["bytes"]/r["average_us"]/1000) < 1e-5
for injection in ["FABRIC_MOCK_CORRUPT","FABRIC_MOCK_PEER_FAIL","FABRIC_MOCK_CLEANUP_FAIL"]:
    report = run("--sizes","4097","--iterations","2","--mode","peer","--json",code=1,extra={injection:"1"})
    r=report["results"][0]
    assert r["status"]=="error" and not r["integrity_pass"] and r["effective_GBps"] is None
report=run("--src","1","--dst","0","--mode","peer","--sizes","10","--json",code=3)
assert report["results"][0]["status"]=="skipped"
for args in [("--src","0","--dst","0"),("--sizes","0"),("--sizes","10,"),("--iterations","0"),("--sizes","268435457"),("--mode","invalid"),("--src","-1"),("--sizes",)]:
    run(*args,code=2)
run("--src","12",code=1)
print("Synthetic transfer tests passed; no physical GPU measured")
