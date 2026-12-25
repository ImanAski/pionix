#!/usr/bin/env python3
"""PioNix Compute Lab 0.3 — fail-closed clock sweeps and experiment journal."""
from __future__ import annotations
import argparse
import csv
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import sqlite3
import sys
import time
import uuid
from pionix import Client, PROMPTS

TESTS = ("cpu.integer", "cpu.popcount", "pio.echo", "pio.invert",
         "pio.reverse", "pio.popcount", "pio.add8", "dma.copy", "sram.march")
RATED_MHZ = 133
MAX_MHZ = 300
FIELDS = ("run_id", "utc", "phase", "requested_mhz", "test", "status",
          "configured_khz", "measured_khz", "seed", "passes", "completed",
          "lanes", "parallel", "signature", "words", "errors", "work_us", "elapsed_us",
          "peak_temp_mc", "words_per_s", "detail")

def utc():
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")

class Journal:
    """Append-only event log. Commit the attempt BEFORE sending a risky command."""
    def __init__(self, directory: Path):
        directory.mkdir(parents=True, exist_ok=True)
        self.run_id = uuid.uuid4().hex
        self.csv_path = directory / f"sweep-{self.run_id}.csv"
        self.db_path = directory / "experiments.sqlite3"
        self.file = self.csv_path.open("x", encoding="utf-8", newline="")
        self.writer = csv.DictWriter(self.file, fieldnames=FIELDS)
        self.writer.writeheader()
        self.db = sqlite3.connect(self.db_path)
        self.db.execute("PRAGMA synchronous=FULL")
        self.db.execute("CREATE TABLE IF NOT EXISTS events (id INTEGER PRIMARY KEY, "
                        "run_id TEXT NOT NULL, utc TEXT NOT NULL, phase TEXT NOT NULL, "
                        "requested_mhz INTEGER, test TEXT, status TEXT NOT NULL, "
                        "configured_khz INTEGER, measured_khz INTEGER, seed INTEGER, "
                        "passes INTEGER, completed INTEGER, lanes INTEGER, parallel INTEGER,"
                        "signature INTEGER, words INTEGER, errors INTEGER, work_us INTEGER, elapsed_us INTEGER,"
                        "peak_temp_mc INTEGER, words_per_s REAL, detail TEXT)")
        self.db.commit()

    def event(self, phase, mhz=None, test=None, status="info", data=None, detail=None):
        data = data or {}
        row = dict.fromkeys(FIELDS)
        row.update(run_id=self.run_id, utc=utc(), phase=phase, requested_mhz=mhz,
                   test=test, status=status)
        for key in FIELDS[6:-2]:
            if key in data and type(data[key]) is int:
                row[key] = data[key]
        if isinstance(data.get("work_us"), int) and data["work_us"] > 0 and isinstance(data.get("words"), int):
            row["words_per_s"] = data["words"] * 1_000_000 / data["work_us"]
        row["detail"] = json.dumps(detail if detail is not None else data, ensure_ascii=False)
        # SQLite is authoritative; a crash between these two writes can leave CSV behind.
        self.db.execute(f"INSERT INTO events ({','.join(FIELDS)}) VALUES ({','.join('?' for _ in FIELDS)})",
                        tuple(row[k] for k in FIELDS))
        self.db.commit()
        self.writer.writerow(row)
        self.file.flush()
        os.fsync(self.file.fileno())
        print(f"{phase:13s} {str(mhz or '-'):>4} MHz {test or '-':14s} {status}", flush=True)

    def close(self):
        self.file.close()
        self.db.close()

def payload(text: str, prefix: str) -> dict:
    lines = [line[len(prefix):] for line in text.splitlines() if line.startswith(prefix)]
    if len(lines) != 1:
        raise RuntimeError(f"expected exactly one {prefix.strip()} response: {text[-1200:]}")
    data = json.loads(lines[0])
    if not isinstance(data, dict):
        raise RuntimeError("invalid device response")
    return data

def integer(data, key):
    value = data.get(key)
    if type(value) is not int:
        raise RuntimeError(f"missing/invalid integer field {key}")
    return value

def measured_clock(data, requested_khz):
    configured = integer(data, "configured_khz")
    measured = integer(data, "measured_khz")
    if configured != requested_khz or measured <= 0 or abs(measured-configured) > configured/100:
        raise RuntimeError(f"clock mismatch: requested {requested_khz}, configured {configured}, measured {measured}")

MASK = 0xffffffff

def lcg_jump(x, n):
    # Compose affine transforms modulo 2**32 to avoid generating full arrays.
    mul, add = 1664525, 1013904223
    while n:
        if n & 1:
            x = (mul*x + add) & MASK
        add = (mul*add + add) & MASK
        mul = (mul*mul) & MASK
        n >>= 1
    return x

def expected_signature(test, passes, seed, lanes):
    def reference(x):
        if test == "cpu.integer": return (x*0x9e3779b9) & MASK
        if test.endswith("popcount"): return bin(x).count("1")
        if test == "pio.invert": return x ^ MASK
        if test == "pio.reverse": return int(f"{x:032b}"[::-1], 2)
        if test == "pio.add8": return (x&255)+((x>>8)&255)
        return x
    state, sig = seed, 2166136261
    for _ in range(passes):
        if test == "sram.march":
            state=lcg_jump(state,1)
            samples=(state,state ^ ((1024*0x9e3779b9)&MASK),
                           state ^ ((2047*0x9e3779b9)&MASK))
        elif test == "dma.copy":
            samples=(lcg_jump(state,1),lcg_jump(state,1025),lcg_jump(state,2048))
            state=samples[-1]
        else:
            samples=(0,lcg_jump(state,65),lcg_jump(state,128))
            state=samples[-1]
            samples=tuple(reference(x) for x in samples)
        for _lane in range(lanes):
            for word in samples:
                sig=((sig^word)*16777619)&MASK
    return sig

def validate_result(data, test, mhz, passes, seed, lanes):
    if data.get("test") != test:
        raise RuntimeError("wrong or unknown benchmark response")
    measured_clock(data, mhz*1000)
    actual_lanes = lanes if test.startswith("pio.") else 1
    for key, expected in (("passes", passes), ("seed", seed), ("lanes", actual_lanes),
                          ("parallel", min(actual_lanes, 6))):
        if integer(data, key) != expected:
            raise RuntimeError(f"unexpected {key} in result")
    for key in ("completed", "words", "errors", "work_us", "elapsed_us", "peak_temp_mc"):
        integer(data, key)
    if data.get("status") != "pass":
        raise RuntimeError(f"device reported {data.get('status')}")
    per_pass = 2048 if test == "dma.copy" else 6*2048 if test == "sram.march" else 128*actual_lanes
    if data["completed"] != passes or data["errors"] != 0 or data["words"] != passes*per_pass:
        raise RuntimeError("incomplete or incorrect result")
    if data["peak_temp_mc"] < -40000 or data["peak_temp_mc"] >= 65000:
        raise RuntimeError("temperature exceeded guard or invalid")
    if integer(data,"signature") != expected_signature(test,passes,seed,actual_lanes):
        raise RuntimeError("independent host output-sample fingerprint mismatch")
    if data["work_us"] < 0 or data["elapsed_us"] < data["work_us"]:
        raise RuntimeError("invalid elapsed times")

def frequencies(stock, start, stop, step):
    if start is None and stop is None:
        return [stock]
    if start is None or stop is None or not 48 <= start <= stop <= MAX_MHZ or step < 1:
        raise ValueError("specify valid --start/--stop (48..300 MHz) and positive --step")
    result = list(range(start, stop+1, step))
    # Explicitly test the end point even when the interval is not divisible by the step.
    if result[-1] != stop:
        result.append(stop)
    return [stock] + [f for f in result if f != stock]

def restore(client, journal, stock):
    data = payload(client.checked("clock restore"), "LAB_CLOCK ")
    measured_clock(data, stock*1000)
    journal.event("restore", stock, status="pass", data=data)

def sweep(args, journal, client_factory=Client):
    client = None
    stock = None
    mhz = None
    test = None
    success = False
    try:
        client = client_factory(args.port, args.timeout)
        client.sync()
        recovery = payload(client.checked("clock recovery"), "LAB_RECOVERY ")
        journal.event("boot", status="watchdog_recovered" if recovery.get("watchdog") else "normal", detail=recovery)
        clock = payload(client.checked("clock info"), "LAB_CLOCK ")
        stock_khz = integer(clock, "stock_khz")
        if stock_khz % 1000 or not 48000 <= stock_khz <= RATED_MHZ*1000:
            raise RuntimeError("unexpected stock clock; refusing sweep")
        stock = stock_khz//1000
        points = frequencies(stock, args.start, args.stop, args.step)
        if max(points) > RATED_MHZ and not args.allow_overclock:
            raise ValueError("overclock requires explicit --allow-overclock")
        restore(client, journal, stock)
        for mhz in points:
            test = None
            journal.event("clock_attempt", mhz, status="pending", detail={"overclock": mhz>RATED_MHZ})
            if mhz > RATED_MHZ:
                client.checked("clock unlock YES")
            reply = client.line(f"clock set {mhz}", PROMPTS[0])
            if any(line.strip() == "error: pll_rejected" for line in reply.splitlines()):
                journal.event("clock", mhz, status="unsupported", detail=reply)
                if mhz == stock:
                    raise RuntimeError("stock clock rejected")
                restore(client, journal, stock)
                continue
            data = payload(reply, "LAB_CLOCK ")
            journal.event("clock", mhz, status="configured", data=data)
            measured_clock(data, mhz*1000)
            for test in args.tests:
                journal.event("bench_attempt", mhz, test, "pending",
                              data={"passes":args.passes,"seed":args.seed,
                                    "lanes":args.lanes if test.startswith("pio.") else 1})
                data = payload(client.checked(f"bench run {test} {args.passes} {args.seed} {args.lanes}"), "LAB_RESULT ")
                # Keep the device result, but never label a rejected result a pass.
                try:
                    validate_result(data, test, mhz, args.passes, args.seed, args.lanes)
                except Exception as exc:
                    status = data.get("status", "invalid")
                    journal.event("bench", mhz, test, "host_rejected" if status=="pass" else str(status),
                                  data=data, detail={"device":data,"validation_error":str(exc)})
                    raise
                journal.event("bench", mhz, test, "pass", data=data)
            journal.event("point", mhz, status="pass", detail={"tests":args.tests})
            restore(client, journal, stock)
        success = True
    except (Exception, KeyboardInterrupt) as exc:
        journal.event("failure", mhz, test, "stopped", detail=str(exc) or type(exc).__name__)
        # Do not continue upward after a fault. Try to recover the same COM port.
        if client:
            try: client.close()
            except Exception: pass
            client = None
        deadline = time.monotonic() + args.reconnect_seconds
        while True:
            candidate = None
            try:
                # A short timeout prevents long hangs during recovery.
                candidate = client_factory(args.port, min(5,args.timeout))
                candidate.sync()
                recovery = payload(candidate.checked("clock recovery"), "LAB_RECOVERY ")
                journal.event("recovery", mhz, status="watchdog_recovered" if recovery.get("watchdog") else "connected", detail=recovery)
                if stock is None:
                    info = payload(candidate.checked("clock info"), "LAB_CLOCK ")
                    sk = integer(info,"stock_khz")
                    if sk%1000 or not 48000<=sk<=133000: raise RuntimeError("unexpected stock clock")
                    stock = sk//1000
                restore(candidate, journal, stock)
                client = candidate
                break
            except Exception as recovery_error:
                if candidate:
                    try: candidate.close()
                    except Exception: pass
                if time.monotonic() >= deadline:
                    journal.event("recovery", mhz, status="unreachable", detail=str(recovery_error))
                    break
                time.sleep(0.5)
    finally:
        if client:
            try: client.close()
            except Exception: pass
    journal.event("finish", status="complete" if success else "failed")
    return success

def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True, help="COM5 on Windows, /dev/ttyACM0 on Linux")
    p.add_argument("--start", type=int, help="MHz; omit both --start/--stop to test stock only")
    p.add_argument("--stop", type=int)
    p.add_argument("--step", type=int, default=5)
    p.add_argument("--allow-overclock", action="store_true", help="explicitly permit experimental clocks above 133 MHz")
    p.add_argument("--passes", type=int, default=20)
    p.add_argument("--seed", type=lambda x:int(x,0), default=1)
    p.add_argument("--lanes", type=int, default=4, help="1..8 PIO lanes, maximum 6 concurrent DMA pairs")
    p.add_argument("--tests", nargs="+", choices=TESTS, default=list(TESTS))
    p.add_argument("--timeout", type=float, default=60, help="host response timeout in seconds")
    p.add_argument("--reconnect-seconds", type=float, default=15)
    p.add_argument("--output", type=Path, default=Path("experiments"))
    return p

def main():
    p=parser()
    args=p.parse_args()
    if not 1<=args.passes<=10000 or not 1<=args.lanes<=8 or not 0<=args.seed<=0xffffffff or not 1<=args.timeout<=3600 or not 0<=args.reconnect_seconds<=120:
        p.error("invalid passes, lanes, seed, timeout or recovery duration")
    try:
        points=frequencies(125,args.start,args.stop,args.step)
        if max(points)>RATED_MHZ and not args.allow_overclock:
            p.error("overclock requires --allow-overclock")
    except ValueError as exc:
        p.error(str(exc))
    journal=Journal(args.output)
    try:
        ok=sweep(args,journal)
        print(f"CSV: {journal.csv_path}\nSQLite: {journal.db_path}")
        if not ok:
            print("Sweep stopped. If restoration could not be confirmed, power-cycle the Pico before proceeding.", file=sys.stderr)
        return 0 if ok else 1
    finally:
        journal.close()

if __name__ == "__main__":
    raise SystemExit(main())
