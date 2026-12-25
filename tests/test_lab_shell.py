import json
import subprocess
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from lab_runner import validate_result
transcript="""clock info
clock set 200
clock unlock YES
clock set 200
clock measure
bench run pio.popcount 3 12 8
clock restore
stress run all 1 5 2
clock recovery
"""
out=subprocess.check_output([sys.argv[1]],input=transcript,text=True)
assert "error: locked" in out,out
clocks=[json.loads(line[len("LAB_CLOCK "):]) for line in out.splitlines() if line.startswith("LAB_CLOCK ")]
assert [c["configured_khz"] for c in clocks]==[125000,200000,200000,125000],clocks
results=[json.loads(line[len("LAB_RESULT "):]) for line in out.splitlines() if line.startswith("LAB_RESULT ")]
assert len(results)==10 and all(r["status"]=="pass" and r["errors"]==0 for r in results),out
assert results[0]["lanes"]==8 and results[0]["parallel"]==6 and results[0]["words"]==3*128*8
for r in results:
    validate_result(r,r["test"],r["configured_khz"]//1000,r["passes"],r["seed"],r["lanes"])
assert "LAB_RECOVERY" in out
print("PASS lab shell: guarded clock change, measurement, benchmark, stress all, restoration, recovery report")
