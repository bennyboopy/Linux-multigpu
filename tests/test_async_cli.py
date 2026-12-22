import json, os, pathlib, subprocess, sys

exe = pathlib.Path(sys.argv[1]).resolve()
lib = pathlib.Path(sys.argv[2]).resolve()
env = dict(os.environ, LD_LIBRARY_PATH=str(lib.parent))

def run(*args, code=0, extra=None):
    p = subprocess.run([str(exe), "async", *args, "--json"], env=dict(env, **(extra or {})), text=True, capture_output=True)
    assert p.returncode == code, (p.returncode, p.stderr, p.stdout)
    return json.loads(p.stdout) if p.stdout else None

report = run("--src", "0", "--dst", "1", "--bytes", "10003", "--chunk", "997", "--slots", "3", "--mode", "both")
assert report["version"] == "0.4.0" and report["synthetic"] is True and report["physical_route_verified"] is False
assert [r["mode"] for r in report["results"]] == ["pinned_staged", "hip_peer"]
for r in report["results"]:
    assert r["status"] == "ok" and r["bytes"] == 10003 and r["chunk_bytes"] == 997 and r["slots"] == 3
    assert r["peak_in_flight"] == 3
    assert r["completed_chunks"] == 11 and r["integrity_pass"] and r["effective_GBps"] > 0

for variable, expected in [("FABRIC_MOCK_ASYNC_CORRUPT", "error"), ("FABRIC_MOCK_ASYNC_FAIL", "error"),
                           ("FABRIC_MOCK_ASYNC_EVENT_FAIL", "error"), ("FABRIC_MOCK_ASYNC_RECORD_FAIL", "error"), ("FABRIC_MOCK_ASYNC_DRAIN_FAIL", "error")]:
    report = run("--src", "0", "--dst", "1", "--bytes", "4099", "--chunk", "1024", "--slots", "2", "--mode", "staged", code=1, extra={variable: "1"})
    r=report["results"][0]
    assert r["status"] == expected and not r["integrity_pass"] and r["effective_GBps"] is None
    if variable=="FABRIC_MOCK_ASYNC_DRAIN_FAIL": assert r["drain_error"]!=0
    if variable=="FABRIC_MOCK_ASYNC_RECORD_FAIL": assert r["drain_error"]==0 and r["completed_chunks"]==0

report = run("--src", "1", "--dst", "0", "--bytes", "31", "--chunk", "7", "--slots", "2", "--mode", "peer", code=3)
assert report["results"][0]["status"] == "skipped" and report["results"][0]["bytes"] == 31
one=run("--src","0","--dst","1","--bytes","1","--mode","staged")
assert one["results"][0]["completed_chunks"]==1 and one["results"][0]["verified_bytes"]==1
for args in [("--src", "0"), ("--src","0","--dst","1","--bytes", "0"),
             ("--src","0","--dst","1","--bytes", "1", "--chunk", "0"),
             ("--src","0","--dst","1","--bytes", "1", "--slots", "0"),
             ("--src","0","--dst","1","--bytes", "-2"),
             ("--src","0","--dst","1","--bytes", "1", "--mode", "invalid"),
             ("--src","0","--dst","0","--bytes","1")]:
    run(*args, code=2)
print("Synthetic async transfer tests passed; no physical GPU measured")
