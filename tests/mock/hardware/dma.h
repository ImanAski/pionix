#ifndef MOCK_DMA_H
#define MOCK_DMA_H
#include <stdint.h>
#include <stdbool.h>
typedef struct { bool ri,wi; unsigned dreq; } dma_channel_config;
enum {DMA_SIZE_32};
#define DREQ_FORCE 0x3fu
int dma_claim_unused_channel(bool);
void dma_channel_unclaim(unsigned);
dma_channel_config dma_channel_get_default_config(unsigned);
void channel_config_set_transfer_data_size(dma_channel_config *,unsigned);
void channel_config_set_read_increment(dma_channel_config *,bool);
void channel_config_set_write_increment(dma_channel_config *,bool);
void channel_config_set_dreq(dma_channel_config *,unsigned);
void dma_channel_configure(unsigned,const dma_channel_config *,volatile void *,const volatile void *,uint32_t,bool);
void dma_start_channel_mask(uint32_t);
bool dma_channel_is_busy(unsigned);
void dma_channel_abort(unsigned);
#endif
