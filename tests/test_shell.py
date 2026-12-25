"""Run a complete shell transcript against the native behavioral mock."""
import subprocess
import sys
commands = """info
pio load 0 invert
pio start 0
pio put 0 0x12345678
pio get 0
pio stop 0
dma run 0 2 0 0xffffffff
pio edit 4 custom
.program custom
.wrap_target
pull block
mov isr, ::osr
push block
.wrap
.end
dma run 4 1 1
pio list
pio edit 2 broken
jmp nowhere
.end
pio edit 2 cancelled
nop
.abort
timeout 1
dma submit 0 2 7
dma jobs
dma result 0
reset
pio list
"""
# On the mock the async result might still be running; reset exercises cleanup.
out = subprocess.check_output([sys.argv[1]], input=commands, text=True)
for expected in (
    "PioNix Compute Lab 0.3", "loaded invert into SM0", "0xedcba987 (3989547399)",
    "0xffffffff (4294967295)", "0x00000000 (0)", "loaded custom into SM4",
    "0x80000000 (2147483648)", "assembly error at line 1:", "cancelled",
    "submitted SM0 job", "all PIO resources released", "PIO0 instruction memory: 0/32 used",
    "PIO1 instruction memory: 0/32 used",
):
    if expected not in out:
        print(out)
        raise AssertionError(f"missing shell output: {expected!r}")
print("PASS shell transcript: manual FIFO, DMA, runtime assembly, errors, jobs, reset")
