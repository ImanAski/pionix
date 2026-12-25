#ifndef PIONIX_LAB_H
#define PIONIX_LAB_H
#include <stdint.h>
#include <stdbool.h>
#define LAB_RATED_KHZ 133000u
#define LAB_CAP_KHZ 300000u /* experimental software bound, not a rating */
#define LAB_TEMP_LIMIT_MC 65000
#define LAB_MAX_PASSES 10000u
#define LAB_WATCHDOG_MAGIC 0x50494f4eu
typedef enum { LAB_OK, LAB_BAD_ARG, LAB_LOCKED, LAB_BUSY, LAB_PLL, LAB_THERMAL, LAB_IO, LAB_MISMATCH } lab_status_t;
typedef struct {
    const char *test;
    lab_status_t status;
    uint32_t seed,configured_khz,measured_khz,passes,completed,lanes,parallel,signature;
    uint64_t words,errors,work_us,elapsed_us;
    int32_t peak_temp_mc;
} lab_result_t;
void lab_init(void);
void lab_poll(void);
void lab_touch(void);
void lab_help(void);
bool lab_command(unsigned argc,char **argv); /* true if command belongs to lab */
const char *lab_status_name(lab_status_t status);
lab_status_t lab_clock_set(uint32_t khz);
lab_status_t lab_clock_restore(void);
void lab_unlock(void);
uint32_t lab_stock_khz(void);
bool lab_recovery(uint32_t *khz,uint32_t *stage,uint32_t *seed);
lab_status_t lab_bench(const char *test,uint32_t passes,uint32_t seed,unsigned lanes,lab_result_t *r);
const char *const *lab_tests(unsigned *n);
#endif
