#ifndef LAB_HW_H
#define LAB_HW_H
#include <stdbool.h>
#include <stdint.h>
/* Board-specific layer. Host tests substitute a deterministic mock. */
void lab_hw_init(void);
uint32_t lab_hw_clock_khz(void);
uint32_t lab_hw_measure_khz(void);
bool lab_hw_set_khz(uint32_t khz);
bool lab_hw_clock_possible(uint32_t khz);
int32_t lab_hw_temp_mc(void); /* estimated millidegrees C; INT32_MIN if invalid */
bool lab_hw_watchdog_reset(void);
uint32_t lab_hw_scratch_read(unsigned i);
void lab_hw_scratch_write(unsigned i,uint32_t v);
void lab_hw_watchdog_arm(void);
void lab_hw_watchdog_feed(void);
void lab_hw_watchdog_disable(void);
bool lab_hw_dma_copy(const uint32_t *src,uint32_t *dst,unsigned words,uint32_t timeout_ms);
#endif
