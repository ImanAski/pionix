# PioNix Compute Lab 0.3.0
Combined 0.2 (clock/telemetry/recovery) and 0.3 (bench/stress/sweep) release.

A bare-metal RP2040 computational laboratory, extending the original PioNix
0.1.0 source archive. The assembler, PIO allocator, FIFO and DMA job APIs,
six built-in kernels and original serial client are preserved. Added:
runtime clock control, reference-clock frequency measurement, watchdog
recovery records, estimated die temperature, deterministic verified benchmarks,
and a Windows-compatible experiment runner with CSV and SQLite logging.

**Status:** source release; native host and behavioral-mock tests pass.
The actual Pico SDK/ARM toolchain was not available in the creation workspace,
so no UF2 or verified cross-compiled binary is included. Physical clock,
thermal, DMA, USB and watchdog behavior still need board testing.

## Build on Windows (Pico SDK 2.2.0)

This release fixes the original linker failure: PICO_STACK_SIZE is now
0x1000 (4 KiB), matching the default RP2040 SCRATCH_Y stack region. The
previous 0x2000 setting overflowed it by 4096 bytes. Real stack high-water
usage has not been measured. Use a fresh build directory.

Your previous CMake/Ninja/ARM GCC setup works with the same build flow.
Extract the new archive, open PowerShell in its pionix folder, and run:

```powershell
$env:PICO_SDK_PATH = "$HOME\.pico-sdk\sdk\2.2.0"

foreach ($tool in @("cmake.exe", "ninja.exe", "arm-none-eabi-gcc.exe")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        $file = Get-ChildItem "$HOME\.pico-sdk" -Filter $tool -Recurse -File |
            Select-Object -First 1
        if ($file) { $env:Path = "$($file.DirectoryName);$env:Path" }
    }
}

cmake -S . -B build-lab -G Ninja -DPICO_BOARD=pico
cmake --build build-lab --parallel
Get-Item .\build-lab\pionix.uf2
```

If the SDK is installed elsewhere, change PICO_SDK_PATH. Requires SDK 2.2.0
with TinyUSB submodule, ARM GCC, Ninja, CMake and Python. The CMake project
warns on a different SDK version. On Linux, set PICO_SDK_PATH to the SDK
2.2.0 checkout and run the same CMake commands. The firmware has no external
RTOS dependency. The RP2350 is deliberately not targeted.

Hold BOOTSEL while plugging in the Pico, then copy build-lab/pionix.uf2 to
the RPI-RP2 drive. Connect to the resulting COM port:

```powershell
[System.IO.Ports.SerialPort]::GetPortNames()
py -m pip install pyserial
py -m serial.tools.miniterm COM5 115200
```

Replace COM5 with your port. Press Enter. USB CDC, not UART, is used.

## First validate at stock clock

Disconnect experimental external circuitry. Start with short tests.

```text
info
clock info
clock recovery
bench list
bench run cpu.integer 10 1
bench run cpu.popcount 10 1
bench run pio.popcount 10 1 4
bench run dma.copy 10 1
bench run sram.march 10 1
stress run all 10 1 4
```

The boot clock is read from the SDK (normally 125 MHz on a standard Pico).
The firmware does not automatically overclock or raise regulator voltage.
Stock means the boot clock, not the RP2040 maximum rated 133 MHz.
The standalone original client is still available, including its destructive
opt-in smoke test (unloads all PIO programs):

```powershell
py tools\pionix.py --port COM5 selftest --reset-all
```

Close miniterm/other serial programs before using the Python client.

## Clock and monitoring commands

| Command | Behavior |
|---|---|
| clock info | Configured/FC0-measured clk_sys in kHz, boot clock, estimated die temperature |
| clock measure | Same measurement (independent reference-clock frequency counter) |
| temp | Same report, temperature in millidegrees C |
| clock unlock YES | Explicit one-use permission to request >133 MHz; expires in 30 s |
| clock set MHz | Integer MHz 48..300; SDK PLL feasibility check; rejects busy PIO/DMA |
| clock restore | Restore boot clock, clear permission; rejects running/pending PIO jobs |
| clock recovery | Last watchdog-interrupted experiment metadata retained for this boot |
| reset | Cancel jobs, unload PIO code, restore boot clock |
| bench list | Registered benchmark names |
| bench run TEST PASSES [SEED] [LANES] | Verified benchmark |
| stress run TEST or all PASSES [SEED] [LANES] | Same verified batch engine; all runs all nine sequentially |

Clock requests beyond 133 MHz require explicit permission every time.
300 MHz is a software experiment bound, not a safe/specification limit or
a promise your board supports it. The SDK may reject particular frequencies
that cannot be synthesized. Configured clock is the SDK's reported value;
measured clock is FC0 counting against clk_ref. A measured/configured
difference >1% fails a benchmark. It is not a calibrated laboratory clock.

Example of a deliberately small out-of-spec experiment; only after stock passes:

```text
clock unlock YES
clock set 136
bench run pio.popcount 20 123 4
clock restore
```

If the board hangs, unplug/power-cycle it if the watchdog cannot recover.
Never use a marginal configuration for important data.

### Guardrails and recovery

- No VREG writes; no automatic voltage changes, no flash-divider changes.
  Overclocking clk_sys also stresses XIP flash timing, SRAM, bus, CPU and PIO.
  A failure cannot be attributed to a specific subsystem just from this test.
- The ADC internal temperature estimate uses nominal 3.3 V reference and
  typical RP2040 transfer coefficients. Calibration/reference errors can be
  substantial. A conservative policy stops tests at an estimated 65 degrees C
  or an invalid/out-of-range reading; **not a hardware safety guarantee**.
  Measure real temperature and supply externally for serious experiments.
- Watchdog: 6-second timeout; 0..3 scratch registers store a magic marker,
  attempted kHz, stage and random seed. SDK scratch registers 4..7 are
  untouched. Stock clock is restored by normal SDK boot after a reset.
  No overclock setting is persisted in flash; power loss can erase metadata.
- During a benchmark the watchdog is serviced after verified batches and
  thermal sampling, not by an unconditional timer interrupt. Existing
  legacy FIFO/DMA commands blocking for >6 s while overclocked can trigger
  recovery. In normal overclocked idle shell operation it is serviced from
  the event loop; thermal checks occur approximately once per second.
- A 30-second command-inactivity lease restores the boot clock. Verified
  benchmark execution is exempt while running (checks every pass).
  Thermal/lease restoration cancels all jobs and unloads all PIO programs;
  a failed experimental benchmark also performs this emergency restoration.
  If restore cannot complete, the watchdog should reset. No guarantee that
  unstable hardware, flash failures, or power faults can be recovered.
- The earliest failure stops the benchmark; the host stops stepping upward
  on mismatch, thermal stop, transport failure or invalid response. A PLL
  rejection alone is logged as unsupported and skipped, without running at
  the rejected frequency. The host attempts to restore stock after each
  tested point and reconnect on failure, but may need manual power cycling.
- The internal watchdog and ADC cannot substitute for an independent
  power/reset supervisor, calibrated temperature probe, or voltage/current
  monitoring. Do not leave an experimental board unattended.

Recovery stage values: 1=clock transition/measurement, 2=overclocked idle,
10..18=benchmark index in bench list order. A recovery flag is only set if
SDK reports a watchdog-enable reset and the Lab magic exists. If USB
re-enumerates with a different COM port, inspect it manually.

## Algorithms and performance definitions

Each pass consumes a reproducible LCG stream, plus edge values where
applicable. CPU multiplication is compared to unsigned shift/add;
CPU popcount uses bit-parallel SWAR compared with a bit-by-bit reference.
PIO outputs are checked word-by-word against independent CPU references.
These verifiers also execute on overclocked silicon, so correlated errors
can escape detection. In addition, the firmware accumulates a 32-bit
word fingerprint from three actual output samples per pass/lane; the host
recomputes the expected fingerprint using independent Python references and
LCG jump-ahead. This detects some correlated errors, but is sampled (not a
full host comparison) and hash collisions are possible. Host tests and stock
reference runs are complementary, not proof of stability.

| Test | Work per pass | Backend | Verification |
|---|---:|---|---|
| cpu.integer | 128 words | ARM core 0 | wraparound multiplication vs shift/add |
| cpu.popcount | 128 words | ARM core 0 | SWAR vs bit count |
| pio.echo | 128 words/lane | PIO + paired DMA | identity |
| pio.invert | 128 words/lane | PIO + paired DMA | complement |
| pio.reverse | 128 words/lane | PIO + paired DMA | reversed bits |
| pio.popcount | 128 words/lane | PIO + paired DMA | bit-by-bit count |
| pio.add8 | 128 words/lane | PIO + paired DMA | sum low two bytes |
| dma.copy | 2048 words | SRAM-to-SRAM DMA | entire copied buffer |
| sram.march | 12288 checked reads | ARM core 0 + reserved 8 KiB SRAM | March C- style transitions and address-sensitive pattern |

PASSES: 1..10000, seed unsigned 32-bit, LANES: 1..8 (PIO only, ignored for
other tests). PIO benchmarks allocate only free machines, alternate PIO
blocks, and clean up their own resources. Identical assembly shares memory
within each block. A loaded but stopped user kernel remains untouched on
successful tests; insufficient resources return busy. A benchmark requires no
running machines or uncollected DMA jobs. Up to six lanes are submitted
concurrently (two DMA channels per lane), eight lanes are processed in two
waves, not eight simultaneous DMA pairs. Very short jobs can finish before
later jobs are submitted. This is measured throughput, not simultaneous
cycle-perfect execution.

DMA uses two fixed 8 KiB arrays, 32-bit transfers, no user addresses, with
500 ms per transaction timeout. SRAM testing only touches a reserved 8 KiB
buffer, not all 264 KiB or live stacks. CPU1, flash XIP isolation, simultaneous
CPU+PIO stress, VREG control, calibrated voltage/power and DSP/FFT libraries
are future work, not claimed in this release.

Machine-readable shell records:

    LAB_CLOCK {"stock_khz":125000,"configured_khz":125000,"measured_khz":125000,"temp_mc":32000,"unlocked":false}
    LAB_RESULT {"test":"cpu.popcount","status":"pass",...}

Numbers above are illustrative, not hardware measurements. Fields:

- configured_khz/measured_khz: requested SDK-reported and measured clk_sys.
- signature: sampled output fingerprint independently verified by the host.
- passes/completed, seed, lanes/parallel, words/errors: requested and
  completed work; a partial failed job may report fewer verified words.
- work_us: time around workload only (CPU kernel, DMA, March pass, or
  PIO job submission/polling); for SRAM the timed test includes verification
  and writes. PIO time includes software/DMA setup, not pure PIO cycles.
- elapsed_us: whole measured experiment from frequency measurement through
  passes, excluding allocator setup/cleanup and serial transmission.
- peak_temp_mc: maximum observed approximate temperature at sample times;
  INT32_MIN denotes invalid.
- status: pass, invalid, locked, busy, pll_rejected, thermal_stop,
  io_failure, mismatch. Pass means the test completed and detected no errors,
  not a guaranteed stable clock.

Host words_per_s = checked words / work_us; blank when time is zero.
For DMA, payload MB/s = words_per_s*4/1e6. Counting read+write traffic doubles
the theoretical payload bytes, not a separate measured SRAM bandwidth.
Use the same algorithm, seed, lanes, passes and temperature for comparisons.
Do not compare SRAM checked reads to CPU arithmetic operations as equivalent
MOPS. For short runs, timer granularity and setup cost matter.

## Windows-compatible automatic sweeps

From the project directory (close the serial terminal first):

```powershell
py -m pip install pyserial

# Stock only; nine tests, 20 passes each, four PIO lanes.
py tools\lab_runner.py --port COM5

# Compare CPU vs PIO popcount at stock.
py tools\lab_runner.py --port COM5 --tests cpu.popcount pio.popcount --passes 100 --lanes 4

# Explicit experimental sweep, starting with a stock baseline.
py tools\lab_runner.py --port COM5 --start 133 --stop 150 --step 2 --allow-overclock --passes 20 --lanes 4 --output experiments
```

Use --timeout (seconds) for long tests; --reconnect-seconds controls the
bounded reconnect attempt on the same COM port. It never advances to
higher frequencies after a failure. The runner checks configured and
measured frequency, seed, pass/word counts, lanes, temperature, output-sample
fingerprint and error status independently of the reported pass flag. It logs the attempt before
sending each clock request or workload; an unmatched pending event identifies
an interrupted run. It records a point pass only when every selected test
passes, and returns exit code 1 if the sweep fails. Unsupported PLL points
are marked separately (not passes). It always includes the SDK boot clock
as a baseline before testing the requested range.

Output:

    experiments/
      sweep-<run_id>.csv
      experiments.sqlite3

SQLite is the authoritative append-only event table; every event is committed
before CSV append/flush. A host crash in the small gap may leave CSV behind.
Rows include UTC, run ID, phase, requested MHz, configured/measured kHz,
test, status, pass counts, seed, lanes, signature, words, errors, time, temperature,
throughput and JSON details. No simulated benchmarks are written to the
user's real experiment database by the test suite.

Example query (SQLite CLI, if installed):

```sql
SELECT requested_mhz, test, words_per_s, peak_temp_mc, errors
FROM events
WHERE phase = 'bench' AND status = 'pass'
ORDER BY requested_mhz, test;
```

Best *observed tested* passing point of a particular run:

```sql
SELECT run_id, MAX(requested_mhz) AS max_tested_pass_mhz
FROM events WHERE phase='point' AND status='pass'
GROUP BY run_id;
```

This does not extrapolate stability or include untested workloads. Use more
passes, repeat with different seeds, and independently monitor temperature.

## Source and extension layout

    src/lab.c          clock policy, watchdog markers, algorithm registry, runner
    src/lab_hw.c       actual SDK clock/ADC/watchdog/DMA adapter
    include/lab*.h     policy interfaces and result record
    tools/lab_runner.py  experiment orchestration and journal
    tests/test_lab.c  clock and benchmark behavioral tests
    tests/test_runner.py  fake serial device tests
    tests/test_lab_shell.py  native shell transcript tests
    tests/mock/lab_hw_mock.c  deterministic mock board adapter
    docs/PIO_MANUAL.md  original full PIO command and assembly reference

Original assembler.c, compute.c, kernels.c and their public headers remain
unchanged byte-for-byte from 0.1.0. All original PIO commands still work.
The root shell/main/CMake were extended. The bench registry in lab.c is
intentionally simple so you can add CPU, PIO or hybrid algorithms; register
a stable name, workload, independent reference, work unit and cleanup path,
then extend the host runner's expected work-count contract.

## Validation

Run native tests on a PC with C11 GCC/Clang, Make and Python 3:

```sh
make test
```

Host tests use a deterministic behavioral mock and fake serial transport;
clock/temperature values are not physical measurements. The target adapter
is syntax-compiled against mock declarations, which cannot verify SDK ABI,
ARM linking, USB, watchdog hardware behavior, or overclock stability.
Read TEST_REPORT.txt for exact executed checks. On your actual board,
verify the stock test suite, clock measurement, recovery and thermal
readings before trying any frequency beyond rating. A successful build
or zero detected errors is not a guarantee of reliability.

### GitHub Actions CI and releases

`.github/workflows/build.yml` runs on pushes, pull requests and manual dispatch:

- `host-tests`: runs `make test` (C tests, lab tests, shell transcripts and
  host runner tests) and checks Python syntax.
- `firmware`: checks out Pico SDK 2.2.0 with submodules, installs the
  `13.2.Rel1` ARM toolchain, and builds the RP2040 firmware (`PICO_BOARD=pico`,
  Release). The resulting `pionix.uf2`, `pionix.elf`, `pionix.bin`,
  `pionix.hex`, `pionix.dis` and `pionix.elf.map` are uploaded as the
  `pionix-firmware` workflow artifact.

Pushing a `v*` tag (for example `v0.3.0`) additionally runs the `release` job,
which publishes a GitHub Release page for that tag with all build outputs and
`SHA256SUMS.txt` attached and automatically generated release notes. Build
directories and experiment logs are excluded from Git via `.gitignore`.

## References

Pico SDK 2.2.0: https://github.com/raspberrypi/pico-sdk/tree/2.2.0
Hardware APIs: https://www.raspberrypi.com/documentation/pico-sdk/hardware.html
RP2040 datasheet: https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf
