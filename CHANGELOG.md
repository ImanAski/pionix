# Changelog

## 0.3.0 (combined 0.2 and 0.3 delivery)
- Fix 8 KiB stack linker failure by reserving 4 KiB with the standard linker.
- 0.2: runtime clock policy, one-use overclock opt-in, FC0 frequency measurement,
  temperature estimate, watchdog scratch recovery, idle lease and restoration.
- 0.3: nine seeded verified CPU/PIO/DMA/SRAM tests, benchmark/stress CLI,
  multi-lane PIO waves, host auto sweeps and durable CSV/SQLite log.
- Preserve original state machine, PIO assembly and DMA implementation.
- No automatic voltage changes or persistent overclock.
- Native model tests only; target build and hardware still need verification.
