"""Contract checks for the synthetic, reversible allocation planner/CLI."""
import ctypes
import json
import os
import pathlib
import subprocess
import sys

exe = pathlib.Path(sys.argv[1]).resolve()
lib = pathlib.Path(sys.argv[2]).resolve()

# Refuse to run this safety-sensitive contract against an unmarked library.
mock = ctypes.CDLL(str(lib))
mock.fabric_mock_hip_marker.restype = ctypes.c_int
assert mock.fabric_mock_hip_marker() == 1
env = dict(os.environ, LD_LIBRARY_PATH=str(lib.parent))

def run(*args, code=0, extra_env=None):
    e = dict(env)
    if extra_env:
        e.update(extra_env)
    p = subprocess.run([str(exe), "alloc", *map(str, args), "--json"],
                       capture_output=True, text=True, env=e)
    assert p.returncode == code, (p.returncode, p.stdout, p.stderr)
    return json.loads(p.stdout)

plan = run("--bytes", str(3 * (1 << 30)))
assert plan["version"] == "0.3.0" and plan["synthetic"] is True
assert plan["mode"] == "plan" and plan["status"] == "ok"
assert plan["requested_bytes"] == 3 * (1 << 30)
assert [b["device"] for b in plan["budgets"]] == [0, 1, 2]
assert [(b["free_bytes"], b["total_bytes"]) for b in plan["budgets"]] == [
    (14 << 30, 16 << 30), (6 << 30, 8 << 30), (3 << 30, 4 << 30)]
assert all("bdf" in b for b in plan["budgets"])
shards = plan["shards"]
assert sum(s["bytes"] for s in shards) == plan["requested_bytes"]
assert [s["offset"] for s in shards] == [0, shards[0]["bytes"],
                                               shards[0]["bytes"] + shards[1]["bytes"]]
assert max(s["bytes"] for s in shards) - min(s["bytes"] for s in shards) <= 1
assert plan["allocated_shards"] == plan["released_shards"] == 0

# Exceeds the combined synthetic budget even with no reserve.
too_large = run("--bytes", str(24 << 30), "--reserve", "0", code=1)
assert too_large["status"] == "error"
assert "budget" in too_large["detail"].lower()

for bad in [("--bytes", "0"), ("--bytes", "1", "--devices", "0,0"),
            ("--bytes", "1", "--devices", "nope")]:
    p = subprocess.run([str(exe), "alloc", *bad, "--json"], capture_output=True,
                       text=True, env=env)
    assert p.returncode == 2, (bad, p.returncode, p.stdout, p.stderr)

bad_index=run("--bytes","1","--devices","3",code=1)
assert bad_index["status"]=="error" and not bad_index["allocated_shards"]

# Commit must name its target devices and remains deliberately small.
commit = run("--bytes", "4096", "--devices", "0,1", "--commit")
assert commit["mode"] == "commit" and commit["status"] == "ok"
assert commit["allocated_shards"] == commit["released_shards"] == 2
assert commit["cleanup_failures"] == 0
p = subprocess.run([str(exe), "alloc", "--bytes", "4096", "--commit", "--json"],
                   capture_output=True, text=True, env=env)
assert p.returncode == 2

failed = run("--bytes", "4096", "--devices", "0,1", "--commit", code=1,
             extra_env={"FABRIC_MOCK_ALLOC_FAIL_DEVICE": "1"})
assert failed["status"] == "error" and failed["allocated_shards"] == 1
assert failed["released_shards"] == 1

cleanup = run("--bytes", "4096", "--devices", "0,1", "--commit", code=1,
              extra_env={"FABRIC_MOCK_ALLOC_FREE_FAIL_DEVICE": "1"})
assert cleanup["status"] == "error"
assert cleanup["allocated_shards"] == 2 and cleanup["released_shards"] == 1
assert cleanup["cleanup_failures"] == 1 and cleanup["first_cleanup_error"] == 9

rollback=run("--bytes","4096","--devices","0,1","--commit",code=1,
             extra_env={"FABRIC_MOCK_ALLOC_FAIL_DEVICE":"1","FABRIC_MOCK_ALLOC_FREE_FAIL_DEVICE":"0"})
assert rollback["allocated_shards"] == 1 and rollback["released_shards"] == 0
assert rollback["cleanup_failures"] == 1
for report in (plan, too_large, commit, failed, cleanup, rollback):
    assert report["synthetic"] is True
    assert not report.get("physical_allocation_tested", False)
print("Synthetic allocation CLI assertions passed — no hardware claims")
