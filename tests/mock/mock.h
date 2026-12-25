#ifndef MOCK_H
#define MOCK_H
#include <stdint.h>
void mock_reset(void);
void mock_advance(unsigned steps);
void mock_add_time(uint64_t us);
unsigned mock_dma_claimed(void);
uint32_t mock_memory_mask(unsigned block);
#endif
