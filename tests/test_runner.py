"""Host-only fake-device tests for logging, result validation and abort policy."""
from pathlib import Path
import csv
import json
import sqlite3
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import lab_runner as lab

class Device:
    def __init__(self, fault=None):
        self.clock=125;self.fault=fault;self.commands=[];self.unlocked=False
    def sync(self):pass
    def close(self):pass
    def checked(self,c):return self.line(c)
    def line(self,c,expected=None):
        del expected
        self.commands.append(c)
        if c=="clock recovery":
            return "LAB_RECOVERY "+json.dumps({"watchdog":False})+"\n"
        if c=="clock unlock YES":
            self.unlocked=True;return "armed\n"
        if c=="clock restore":self.clock=125
        if c.startswith("clock set "):
            f=int(c.split()[-1])
            if f==137:return "error: pll_rejected\n"
            if f>133 and not self.unlocked:raise AssertionError("not unlocked")
            self.unlocked=False;self.clock=f
        if c.startswith("clock "):
            return "LAB_CLOCK "+json.dumps(dict(stock_khz=125000,configured_khz=self.clock*1000,measured_khz=self.clock*1000,temp_mc=32000))+"\n"
        if c.startswith("bench run "):
            _,_,test,passes,seed,lanes=c.split();passes,seed,lanes=map(int,(passes,seed,lanes))
            if self.fault=="disconnect" and self.clock>133:raise TimeoutError("no response")
            lanes=lanes if test.startswith("pio.") else 1
            r=dict(test=test,status="pass",seed=seed,passes=passes,completed=passes,lanes=lanes,parallel=min(lanes,6),
                   configured_khz=self.clock*1000,measured_khz=self.clock*1000,words=passes*128*lanes,errors=0,
                   work_us=20,elapsed_us=40,peak_temp_mc=32000,signature=lab.expected_signature(test,passes,seed,lanes))
            if self.fault=="mismatch" and self.clock>133:r.update(status="mismatch",errors=1)
            if self.fault=="signature" and self.clock>133:r["signature"]^=1
            return "LAB_RESULT "+json.dumps(r)+"\n"
        raise AssertionError(c)

class TestRunner(unittest.TestCase):
    def go(self, fault=None, allow=True):
        d=Device(fault)
        with tempfile.TemporaryDirectory() as td:
            a=lab.parser().parse_args(["--port","COM5","--start","136","--stop","138","--step","1",
                 "--tests","pio.popcount","--passes","2","--lanes","8","--reconnect-seconds","0",
                 "--output",td]+(["--allow-overclock"] if allow else []))
            j=lab.Journal(Path(td))
            ok=lab.sweep(a,j,lambda port,timeout:d)
            j.close()
            with sqlite3.connect(j.db_path) as db:
                rows=db.execute("select phase,requested_mhz,status from events order by id").fetchall()
            with j.csv_path.open(newline="") as file:
                self.assertEqual(len(list(csv.DictReader(file))),len(rows))
            return ok,rows,d
    def test_sweep(self):
        ok,rows,d=self.go()
        self.assertTrue(ok)
        self.assertIn(("clock",137,"unsupported"),rows)
        self.assertIn(("bench",138,"pass"),rows)
        self.assertEqual(d.clock,125)
    def test_failures_stop(self):
        for fault in ("mismatch","disconnect","signature"):
            ok,rows,d=self.go(fault)
            self.assertFalse(ok)
            self.assertIn(("failure",136,"stopped"), rows)
            self.assertFalse(any("clock set 138"==c for c in d.commands))
            self.assertEqual(d.clock,125)
    def test_optin(self):
        ok,rows,d=self.go(allow=False)
        self.assertFalse(ok)
        self.assertNotIn("clock set 136",d.commands)
    def test_ranges(self):
        self.assertEqual(lab.frequencies(125,133,145,5),[125,133,138,143,145])
        self.assertEqual(lab.frequencies(125,None,None,5),[125])
        with self.assertRaises(ValueError):lab.frequencies(125,140,130,5)

if __name__=="__main__":unittest.main()
