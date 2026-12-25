#!/usr/bin/env python3
"""Optional USB-serial host client for PioNix (requires pyserial)."""
from __future__ import annotations
import argparse
from pathlib import Path
import re
import sys
import time

PROMPTS = (b"pionix> ", b"asm> ")

class Client:
    def __init__(self, port: str, timeout: float):
        try:
            import serial
        except ImportError as exc:
            raise RuntimeError("Install pyserial: python -m pip install pyserial") from exc
        self.serial = serial.Serial(port, baudrate=115200, timeout=0.1, write_timeout=5)
        self.timeout = timeout
        self.buffer = bytearray()

    def close(self):
        self.serial.close()

    def prompt(self) -> tuple[str, bytes]:
        deadline = time.monotonic() + self.timeout
        while time.monotonic() < deadline:
            # Search for an actual prompt suffix, not a byte inside arbitrary output.
            for marker in PROMPTS:
                index = self.buffer.find(marker)
                if index >= 0 and (index == 0 or self.buffer[index-1] in (10, 13)):
                    text = bytes(self.buffer[:index]).decode("utf-8", errors="replace")
                    del self.buffer[:index+len(marker)]
                    return text, marker
            self.buffer.extend(self.serial.read(self.serial.in_waiting or 1))
            if len(self.buffer) > 65536:
                raise RuntimeError("Unexpectedly large reply (not a PioNix shell?)")
        raise TimeoutError("No PioNix prompt; check serial port and board, or increase --timeout")

    def sync(self):
        # Do not silently run an incomplete command from an abandoned editor.
        self.serial.reset_input_buffer()
        self.buffer.clear()
        self.serial.write(b"\x03")
        self.prompt()

    def line(self, command: str, expected: bytes | None = None) -> str:
        if "\r" in command or "\n" in command:
            raise ValueError("one shell line at a time")
        if len(command.encode("ascii")) >= 1600:
            raise ValueError("command exceeds shell line limit")
        self.serial.write(command.encode("ascii") + b"\r")
        text, marker = self.prompt()
        if expected and expected != marker:
            raise RuntimeError(f"unexpected shell state:\n{text}")
        return text

    def checked(self, command: str) -> str:
        text = self.line(command, PROMPTS[0])
        if re.search(r"(?m)^(?:error:|assembly error)", text):
            raise RuntimeError(text.strip())
        return text

    def load(self, sm: int, path: Path, name: str):
        if not 0 <= sm < 8:
            raise ValueError("SM must be 0..7")
        if not re.fullmatch(r"[a-zA-Z0-9_-]{1,31}", name):
            raise ValueError("invalid kernel name")
        lines = path.read_text(encoding="utf-8").splitlines()
        if any(len(line.encode("ascii")) >= 128 or line in (".end", ".abort") for line in lines):
            raise ValueError("assembly contains an invalid line")
        if sum(len(line)+1 for line in lines) >= 4096:
            raise ValueError("assembly file exceeds 4095 bytes")
        self.line(f"pio edit {sm} {name}", PROMPTS[1])
        for line in lines:
            self.line(line, PROMPTS[1])
        return self.checked(".end")

def selftest(client: Client):
    # Explicitly destructive to running PioNix jobs; opt-in in CLI.
    client.checked("reset")
    try:
        cases = (
            ("echo", [0, 0x12345678, 0xFFFFFFFF], [0, 0x12345678, 0xFFFFFFFF]),
            ("invert", [0, 0xFFFFFFFF], [0xFFFFFFFF, 0]),
            ("reverse", [1, 0x80000000], [0x80000000, 1]),
            ("popcount", [0, 0xFFFFFFFF, 0x12345678], [0, 32, 13]),
            ("add8", [0x0201, 0xFFFF], [3, 510]),
        )
        for name, inputs, expected in cases:
            client.checked(f"pio load 0 {name}")
            cmd = f"dma run 0 {len(expected)} " + " ".join(hex(x) for x in inputs)
            reply = client.checked(cmd)
            values = [int(x, 16) for x in re.findall(r"(?m)^0x([a-fA-F0-9]{8}) \(", reply)]
            if values != expected:
                raise RuntimeError(f"{name}: expected {expected}, got {values}\n{reply}")
            print(f"PASS {name}")
            client.checked("pio unload 0")
    finally:
        client.checked("reset")

def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True, help="/dev/ttyACM0 or COM5")
    p.add_argument("--timeout", type=float, default=35, help="host response timeout, seconds")
    sub = p.add_subparsers(dest="action", required=True)
    cmd = sub.add_parser("cmd", help="send a shell command")
    cmd.add_argument("command", nargs=argparse.REMAINDER)
    load = sub.add_parser("load", help="assemble and load a local file into a free SM")
    load.add_argument("sm", type=int)
    load.add_argument("path", type=Path)
    load.add_argument("--name")
    test = sub.add_parser("selftest", help="hardware smoke test (resets all PIO jobs/programs)")
    test.add_argument("--reset-all", required=True, action="store_true", help="confirm resetting all PioNix state")
    args = p.parse_args()
    client = None
    try:
        if args.timeout <= 0:
            raise ValueError("--timeout must be positive")
        client = Client(args.port, args.timeout)
        client.sync()
        if args.action == "cmd":
            if not args.command:
                raise ValueError("provide a shell command")
            print(client.checked(" ".join(args.command)), end="")
        elif args.action == "load":
            print(client.load(args.sm, args.path, args.name or args.path.stem), end="")
        else:
            selftest(client)
        return 0
    except (RuntimeError, ValueError, TimeoutError, OSError) as exc:
        print(f"pionix: {exc}", file=sys.stderr)
        return 1
    finally:
        if client:
            client.close()

if __name__ == "__main__":
    raise SystemExit(main())
