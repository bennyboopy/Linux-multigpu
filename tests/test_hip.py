import json, os, pathlib, subprocess, sys
exe = pathlib.Path(sys.argv[1]).resolve()
lib = pathlib.Path(sys.argv[2]).resolve()
env = dict(os.environ, LD_LIBRARY_PATH=str(lib.parent))
r = subprocess.run([str(exe),"scan","--json"],env=env,text=True,capture_output=True,check=True)
data = json.loads(r.stdout)
assert "synthetic" in data["hip"]["status"]
assert data["hip"]["device_bdfs"] == ["0000:02:00.0","0000:03:00.0",None], data["hip"]
assert data["hip"]["peer_capability"] == [[None,True,None],[False,None,None],[None,None,None]], data["hip"]
assert not data["physical_p2p_tested"]
print("Synthetic HIP ABI assertions passed — no hardware validation")
