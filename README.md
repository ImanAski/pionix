# PioNix 0.1.0

A small interactive **PIO computing monitor** for Raspberry Pi Pico (RP2040).
It treats the eight state machines as allocatable coprocessors. Assemble a
new program in a USB terminal, load it into instruction memory, and stream
data through it without reflashing the RP2040.

This is the foundation of a specialized operating system, not a POSIX kernel.
It is intentionally plain C11 using the Pico C/C++ SDK. There is no RTOS,
heap allocation in the monitor, third-party firmware dependency, filesystem,
native user-process loader, or memory protection. Core 0 runs the monitor and
cooperative job manager; core 1 is reserved for future work.

## Architecture

    PC terminal / Python serial client
                   | USB CDC
               CLI shell
                   |
       +-----------+-----------+
       | Runtime assembler     |
       | Compute/job manager   |
       +-----------+-----------+
                   |
            Pico SDK / MMIO
             /           \
          PIO 0          PIO 1
        32 words        32 words
       SM0..SM3        SM4..SM7
             \           /
             DMA / SRAM buffers

- **Runtime assembler**: two passes, local labels, relocatable jumps, wrap range,
  delays, all nine RP2040 PIO instruction families, plus NOP. Errors report line
  numbers. No flash writes are performed.
- **Resource manager**: eight explicitly allocated SMs; 32 shared instruction
  words per PIO block; identical instruction sequences share a load, and the
  last owner releases it. Checked allocation and GPIO reservation.
- **Data plane**: individual FIFO transactions or paired 32-bit DMA transfers
  using hardware DREQ pacing. There are up to 128 input and output words per
  transaction. Up to six two-channel jobs can run at once, subject to all
  other resource constraints; RX-only jobs use one DMA channel.
- **Cooperative scheduler**: asynchronous DMA submits, status, collection,
  cancellation, timeouts, resource cleanup. The PIO engines and DMA execute
  independently while the CPU polls job status.
- **Built-in kernels**: loopback, bitwise inversion, bit reversal, population
  count, packed 8-bit addition and a GPIO span generator.
- **Host tooling**: local C tests, behavioral PIO/DMA mock, shell integration
  tests, Python serial uploader and explicit opt-in hardware smoke test.

## Files

    pionix/
    ├── CMakeLists.txt       RP2040 target build
    ├── Makefile             native host tests
    ├── include/             public module interfaces
    ├── src/
    │   ├── main.c          boot + cooperative event loop
    │   ├── assembler.c     two-pass runtime assembler
    │   ├── compute.c       state-machine allocator, FIFO, DMA jobs
    │   ├── kernels.c       built-in source code
    │   └── shell.c         USB serial command interpreter
    ├── kernels/            standalone .pio examples
    ├── tools/pionix.py     optional PC-side tool
    └── tests/              host tests, mock Pico SDK, shell transcript

## 1. Build and flash

### Prerequisites

- A standard Raspberry Pi Pico/RP2040 board.
- Pico SDK **2.x**, with its submodules (especially TinyUSB).
- CMake, GCC ARM embedded toolchain, native build tools, Python 3.

Linux example (Debian/Ubuntu):

```sh
sudo apt install git cmake build-essential gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib python3
git clone --recurse-submodules https://github.com/raspberrypi/pico-sdk.git
export PICO_SDK_PATH="$(realpath pico-sdk)"
```

On Arch Linux install the equivalent CMake, GCC ARM embedded and newlib
packages, or use a Pico SDK toolchain installation. On Windows, the official
Raspberry Pi Pico VS Code extension can install the SDK and compiler; set
PICO_SDK_PATH to your SDK's absolute path.

From this repository:

```sh
cmake -S . -B build -DPICO_BOARD=pico -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

For PowerShell or a different SDK location, pass
-DPICO_SDK_PATH=C:/path/to/pico-sdk (quote paths with spaces) rather than
setting an environment variable in Bash.

Expected build outputs: **build/pionix.elf** and **build/pionix.uf2**.
Hold BOOTSEL while connecting USB; copy the generated UF2 to the
RPI-RP2 mass-storage drive. The board reboots and enumerates as USB serial.
If using a custom RP2040 board, validate pin mapping and flash configuration
before using PIO GPIO outputs. This project targets RP2040, not RP2350.

Linux terminal:

```sh
picocom -b 115200 /dev/ttyACM0
```

Use the actual device name, and ensure the user has permission to open it.
On Windows use the appropriate COM port in PuTTY or another serial terminal.
USB CDC is used; UART console is disabled. The nominal baud rate is for
terminal compatibility. Use local echo **off** (the shell echoes input).
Press Enter after connecting to see the prompt.

> Build status: an ARM compiler and Pico SDK were unavailable in the authoring
> workspace. Firmware/UF2 compilation and real-board execution have **not**
> been verified. See the host tests and hardware smoke test below.

## 2. First CLI session

```text
pionix> help
pionix> info
pionix> kernels
pionix> pio list
pionix> pio load 0 invert
pionix> pio start 0
pionix> pio put 0 0x12345678
pionix> pio get 0
0xedcba987 (3989547399)
pionix> pio stop 0
pionix> dma run 0 3 0 0x12345678 0xffffffff
0xffffffff (4294967295)
0xedcba987 (3989547399)
0x00000000 (0)
pionix> pio unload 0
```

Example outputs are the expected values, not captured hardware performance.
The DMA command performs a fresh start and stops the SM when its requested
input/output transfers have completed, or when it times out. PIO start
also performs a fresh start: do not expect to resume at a previous PC.

### PIO arithmetic

```text
pionix> pio load 0 popcount
pionix> dma run 0 4 0 0xff 0x80000000 0xffffffff
0x00000000 (0)
0x00000008 (8)
0x00000001 (1)
0x00000020 (32)
pionix> pio load 4 add8
pionix> dma run 4 3 0x0201 0x0503 0xffff
0x00000003 (3)
0x00000008 (8)
0x000001fe (510)
```

Add8 interprets a word's low byte as A and the next byte as B; upper bits
are ignored. The result is a 9-bit sum. Internally it computes ~(~A - B)
with decrement instructions, not a native hardware addition. This is a
deliberately unconventional experiment, likely slower than ARM addition.

Popcount keeps its count complemented in ISR, shifts out one bit at a
time, and decrements the complemented count for each set bit. At the end,
it inverts the result. Built-in popcount, add8, and span require the
default right-shifting OSR and disabled automatic pulls/pushes.

### Assemble your own kernel over USB

```text
pionix> pio edit 2 custom
asm> .program custom
asm> .wrap_target
asm> pull block
asm> mov isr, ::osr
asm> push block
asm> .wrap
asm> .end
pionix> pio dump 2
pionix> dma run 2 2 1 0x80000000
0x80000000 (2147483648)
0x00000001 (1)
```

Paste just the assembly, **not** the displayed prompts. The monitor accepts
CR, LF and CRLF, and supports Backspace, basic line editing and Ctrl-C to
cancel an unfinished input/editor. The source is compiled only at .end.
An assembly error does not allocate or partially load a kernel. The source
and output image are limited to 4095 bytes and 32 instructions, respectively.
The editor operates on a free SM; unload an existing program first.
Runtime-loaded programs disappear after reset or power loss.

### Parallel DMA jobs

```text
pionix> reset
pionix> pio load 0 popcount
pionix> pio load 4 reverse
pionix> dma submit 0 3 0 0xff 0xffffffff
pionix> dma submit 4 3 1 2 3
pionix> dma jobs
pionix> dma result 0
pionix> dma result 4
pionix> pio unload 0
pionix> pio unload 4
```

Submit to different state machines. For sustained overlap use longer kernels
or batches. Short jobs may finish before a subsequent USB command arrives.
DMA result returns resource busy if the corresponding job still runs;
retry after DMA jobs reports DONE or FAILED. DMA result consumes the result
slot (including a failed result). DMA cancel discards a pending or
completed job. Reset aborts jobs and unloads all kernels, without rebooting.

### GPIO/span experiment

If using an otherwise disconnected standard Pico, connect the chosen pins only
to suitable high-impedance logic inputs (for example a logic analyzer). Use
the correct 3.3 V logic levels; do not connect outputs to other driven outputs.

```text
pionix> pio load 2 span
pionix> pio pins 2 2 4
pionix> pio clock 2 256
pionix> pio start 2
pionix> pio put 2 0x00030064
pionix> pio put 2 0x00000000
pionix> pio stop 2
pionix> pio unload 2
```

Bits 15:0 are the loop count; bits 19:16 contain a four-bit pin value.
Span holds that value during its count+1 decrement-loop cycles and
instruction/command overhead. FIFO stalls can extend the hold indefinitely.
This is a simple span generator, **not** a pixel-accurate VGA driver.

## 3. Command reference

| Command | Parameters / behavior |
| --- | --- |
| help, info | Commands and clock/resource information |
| kernels, source NAME | List built-ins and their source |
| pio list | All eight SMs and per-block instruction occupancy |
| pio load SM NAME | Load built-in program on a free SM |
| pio edit SM NAME | Enter multiline assembler editor |
| pio dump SM | Local instructions and calculated relocated jump words |
| pio start SM | Clean-start from first instruction |
| pio stop SM | Disable execution; last pin values remain |
| pio unload SM | Unload program and release reserved GPIOs |
| pio clock SM DIV | PIO clock = clk_sys / DIV, 1..65536 |
| pio pins SM BASE COUNT | Reserve 0..5 consecutive output GPIOs (stopped) |
| pio shift SM right AP PULL_T AU PUSH_T | Configures both shift directions; AP/AU=0 or 1, thresholds 1..32 (stopped); left also supported |
| pio put SM WORD | FIFO input (bounded wait) |
| pio get SM | FIFO output (bounded wait) |
| dma run SM NOUT WORD... | Blocking transaction, NOUT 1..128 |
| dma submit SM NOUT WORD... | Nonblocking transaction |
| dma jobs | Job states/counters |
| dma result SM | Collect and release finished job |
| dma cancel SM | Abort/discard job |
| timeout MS | Timeout for FIFO/DMA operations (1..30000 ms) |
| reset | Release all PIO programs and jobs |
| clear | ANSI terminal clear |

SM 0..3 maps to PIO0 hardware SM 0..3; SM 4..7 maps to PIO1 hardware
SM 0..3. Words accept unsigned decimal, hex (0x), binary (0b).
An input batch must fit in one line and contain no more than 128 words.
An RX-only job takes no input words. Non-output kernels (e.g. span) use
the manual FIFO interface; there is no TX-only DMA completion command
because FIFO delivery alone does not prove a kernel has finished executing.

## 4. Runtime assembler syntax

| Family | Example |
| --- | --- |
| JMP | jmp label ; jmp x-- label ; jmp !x label |
| WAIT | wait 1 gpio 2 ; wait 0 pin 0 ; wait 1 irq 0 rel |
| IN | in x, 8 |
| OUT | out x, 8 |
| PUSH | push block ; push iffull noblock |
| PULL | pull block ; pull ifempty noblock |
| MOV | mov isr, osr ; mov x, ~y ; mov isr, ::osr |
| IRQ | irq 2 ; irq set 2 ; irq wait 1 rel ; irq clear 0 |
| SET | set x, 31 |
| NOP | nop [7] |

- Lowercase instructions and registers; case-sensitive labels.
- Optional .program NAME; .wrap_target; .wrap; defaults wrap over full
  program. Entry is always the first instruction, so a prologue may appear
  before .wrap_target.
- Labels like loop: or loop: jmp x-- loop, without a space before the colon.
- Semicolon and double-slash comments, comma or whitespace-separated operands.
- [n] delay in the range 0..31, no side-set.
- JMP supports !x, x--, !y, y--, x!=y, pin, !osre.
- JMP addresses are local (0..length-1); SDK relocates them at load time.
  Computed PC/EXEC instructions use physical PIO semantics and are not
  automatically relocated: use pio dump to inspect the offset.
- This is not a full clone of pioasm: no .side_set, .origin, .define,
  .word, macros, expression evaluation, embedded C blocks or public labels.
  MOV modifiers must be attached to the source (~x, !x, ::x).
  Use plain decimal/hex/binary literals, not arithmetic expressions.

## 5. Host client

Optional; firmware itself requires no Python package.

```sh
python3 -m pip install pyserial
python3 tools/pionix.py --port /dev/ttyACM0 cmd info
python3 tools/pionix.py --port /dev/ttyACM0 load 0 kernels/popcount.pio
python3 tools/pionix.py --port /dev/ttyACM0 cmd dma run 0 3 0 0xff 0xffffffff
```

Close the other serial terminal first. The client sends Ctrl-C to cancel any
unfinished shell/editor input when it connects. It does not reboot or unload
existing programs. The host can keep a directory of PIO code and load files
on demand; no embedded filesystem is required for this workflow.

## 6. Using the compute API in C

The API is deliberately independent of the shell. Here is a synchronous
application using the same allocator. Call once after compute_init():

```c
#include "compute.h"
#include "kernels.h"

void example(void) {
    const kernel_t *k = kernel_find("popcount");
    pio_image_t image;
    asm_error_t err;
    if (!k || !pio_assemble(k->source, &image, &err)) return;

    if (compute_load(0, k->name, &image) != COMPUTE_OK) return;

    uint32_t input[] = {0, 0xff, 0xffffffffu};
    uint32_t output[3];
    uint64_t elapsed_us;
    compute_status_t st = compute_dma(
        0, input, 3, output, 3, 1000, &elapsed_us);
    if (st == COMPUTE_OK) {
        // output = {0, 8, 32}
        // elapsed_us includes software overhead; not an exact PIO cycle count.
    }
    compute_unload(0);
}
```

Alternatively use compute_job_submit, poll through compute_poll(),
and collect via compute_job_result. For extensions, keep all allocator/job
calls on the monitor's core. The runtime assembler is non-reentrant and uses
fixed static scratch memory. The API does not provide synchronization across
ARM cores, and must not be used from interrupt handlers without redesign.

### DMA protocol and ownership

Every job owns up to 128 input and 128 output words in static SRAM. DMA uses
the private buffers, not raw user-supplied memory addresses. The monitor
claims channels through the SDK; it arms RX before TX, starts the SM, then
polls completion. An output-producing kernel must emit the requested output
count and consume its required input. TX completion means words were handed
to the FIFO, not necessarily processed. DMA completion is an output-count
contract, not a general kernel HALT signal; excess results can be dropped.

On completion, the engine disables the state machine, clears the FIFOs and
releases channels. A job result remains in RAM until collected or discarded.
On timeout or cancellation it aborts the DMA channels before releasing them.
The core polls jobs, so the recorded time and timeout detection can be late
by software/USB latency. This is not a real-time watchdog. The firmware does
not enable DMA interrupts; integrations that add DMA IRQs need to handle
RP2040 DMA abort errata appropriately.

## 7. Testing

Run these native tests on a PC with GCC/Clang, Make and Python 3:

```sh
make test
```

Tests check assembler encodings, syntax and bounds, shared code allocation,
PIO relocation in a host behavioral model, exhaustion, GPIO ownership, FIFO
round-trip, parallel DMA jobs, 128-word randomized arithmetic batches,
timeouts, cancellation, rollback, reset, and a complete shell session.
The model implements only the tested subset of PIO, not electrical or cycle
behavior, auto-shifting, pin timing, interrupts or bus contention. Its
measured timings are meaningless for a physical RP2040.

After building and flashing, run an **opt-in destructive** on-device check.
This resets all PioNix programs/jobs before and after the test:

```sh
python3 tools/pionix.py --port /dev/ttyACM0 selftest --reset-all
```

The check compares results for the five arithmetic/streaming kernels using
physical DMA and PIO. Disconnect external experimental wiring if needed.
No hardware execution was performed in the creation environment.

### GitHub Actions CI and releases

`.github/workflows/build.yml` runs on pushes, pull requests and manual dispatch:

- `host-tests`: runs `make test` and checks Python syntax.
- `firmware`: checks out Pico SDK 2.2.0 with submodules, installs the
  `13.2.Rel1` ARM toolchain, and builds the RP2040 firmware (`PICO_BOARD=pico`,
  Release). The resulting `pionix.uf2`, `pionix.elf`, `pionix.bin`,
  `pionix.hex`, `pionix.dis` and `pionix.elf.map` are uploaded as the
  `pionix-firmware` workflow artifact.

Pushing a `v*` tag (for example `v0.1.0`) additionally runs the `release` job,
which publishes a GitHub Release page for that tag with all build outputs and
`SHA256SUMS.txt` attached and automatically generated release notes. Build
directories are excluded from Git via `.gitignore`.

### Validation recorded during creation

- Native C11 compilation with -Wall -Wextra -Wshadow -Wpedantic -Werror.
- All native assembler, runtime-model, arithmetic and shell tests passed.
- AddressSanitizer and UndefinedBehaviorSanitizer tests passed with leak
  detection disabled (LeakSanitizer could not run in the container).
- Python files passed bytecode compilation. Actual USB transport not tested.
- No target build, no flashed board, and no measured MOPS claims.

## 8. Boundaries and extension roadmap

This is trusted, single-user firmware. Do not execute arbitrary untrusted
PIO code. There is no sandbox: instructions such as computed PC/EXEC, IRQ
and pin reads can access shared PIO state. Pin reservation prevents overlap
through the monitor's API, not malicious program behavior. GPIO outputs are
initialized low upon startup. Stopping an SM preserves its last output;
unloading returns reserved pins to input/SIO. Restricted pin list excludes
the standard Pico's board-specific GP23, GP24, GP25, GP29. There is no
voltage or electrical conflict detection.

Suggested order of development:

1. **Hardware validation**: build/flash, smoke test, verify PIO timing with a
   logic analyzer, inspect real DMA throughput and timeout behavior.
2. **Trace and debug**: hardware register snapshots (PC, FIFO levels, flags);
   cycle-aware instruction stepping; full disassembler and safe status reports.
3. **Storage**: flash LittleFS plus power-loss-safe program manifests. Avoid
   flash erase/program during XIP or critical USB/PIO scheduling; use the SDK's
   safe flash execution mechanism and a dedicated storage partition.
4. **Dataflow**: buffered PIO RX → SRAM → PIO TX DMA links with backpressure;
   allocate staging buffers and DREQ-aware DMA pairs. Avoid assuming direct
   SM-to-SM FIFO routing or two simultaneous DREQ sources on one DMA channel.
5. **Core 1**: CPU worker queue and a multicore-safe memory-ownership protocol.
6. **Compute compiler**: typed graph IR, assembler support for side-set,
   code/data stream scheduling, allocation and benchmark reporting.
7. **Kernel packages**: metadata for expected input/output counts, dependencies,
   shift direction, clocks, pins, and resource limits; persistent install
   and command namespace.

## References

- Raspberry Pi Pico SDK: https://github.com/raspberrypi/pico-sdk
- Hardware API reference: https://www.raspberrypi.com/documentation/pico-sdk/hardware.html
- RP2040 datasheet: https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf
- Pico examples: https://github.com/raspberrypi/pico-examples
