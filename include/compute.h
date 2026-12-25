#ifndef PIONIX_COMPUTE_H
#define PIONIX_COMPUTE_H
#include "assembler.h"
#include <stdbool.h>
#include <stdint.h>
#define COMPUTE_SMS 8
#define DMA_WORD_MAX 128
#define COMPUTE_NAME_MAX 32
typedef struct {
    bool loaded, running, shift_right, autopull, autopush;
    uint8_t offset, pin_count, pin_base, pull_threshold, push_threshold;
    float divider;
    char name[COMPUTE_NAME_MAX];
    pio_image_t image;
} compute_sm_t;
typedef enum { COMPUTE_OK, COMPUTE_BAD_ARG, COMPUTE_BUSY, COMPUTE_EMPTY,
               COMPUTE_NO_SPACE, COMPUTE_TIMEOUT, COMPUTE_NO_DMA, COMPUTE_CANCELLED } compute_status_t;
const char *compute_error(compute_status_t s);
void compute_init(void);
const compute_sm_t *compute_info(unsigned id);
compute_status_t compute_load(unsigned id,const char *name,const pio_image_t *image);
compute_status_t compute_unload(unsigned id);
compute_status_t compute_start(unsigned id);
compute_status_t compute_stop(unsigned id);
compute_status_t compute_clock(unsigned id,float divider);
compute_status_t compute_pins(unsigned id,unsigned base,unsigned count);
compute_status_t compute_shift(unsigned id,bool right,bool autopull,unsigned pull_threshold,bool autopush,unsigned push_threshold);
compute_status_t compute_put(unsigned id,uint32_t word,uint32_t timeout_ms);
compute_status_t compute_get(unsigned id,uint32_t *word,uint32_t timeout_ms);
/* Exclusive clean-start transaction. Stops target on completion or timeout. */
compute_status_t compute_dma(unsigned id,const uint32_t *tx,unsigned ntx,uint32_t *rx,unsigned nrx,
                             uint32_t timeout_ms,uint64_t *elapsed_us);
typedef enum { JOB_FREE, JOB_RUNNING, JOB_DONE, JOB_FAILED } job_state_t;
typedef struct {
    job_state_t state;
    compute_status_t status;
    unsigned ntx,nrx;
    uint64_t elapsed_us;
} compute_job_info_t;
/* DMA jobs own fixed SRAM buffers and up to two channels per SM. A completed
   job holds its result until collected or cancelled. Single-threaded API. */
const compute_job_info_t *compute_job_info(unsigned id);
compute_status_t compute_job_submit(unsigned id,const uint32_t *tx,unsigned ntx,unsigned nrx,uint32_t timeout_ms);
compute_status_t compute_job_result(unsigned id,uint32_t *rx,unsigned capacity,unsigned *nrx,uint64_t *elapsed_us);
compute_status_t compute_job_cancel(unsigned id);
void compute_poll(void);
void compute_reset(void);
#endif
