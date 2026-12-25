#include "compute.h"
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include <string.h>
#include <math.h>

static compute_sm_t sms[COMPUTE_SMS];
typedef struct {
    compute_job_info_t info;
    int txch,rxch;
    uint64_t started;
    uint32_t timeout_ms;
    uint32_t tx[DMA_WORD_MAX],rx[DMA_WORD_MAX];
} job_t;
static job_t jobs[COMPUTE_SMS];
static bool job_running(unsigned id) { return jobs[id].info.state==JOB_RUNNING; }
static PIO block_for(unsigned id) { return id<4?pio0:pio1; }
static unsigned local_sm(unsigned id) { return id%4; }
static bool valid(unsigned id) { return id<COMPUTE_SMS; }
static struct pio_program program_for(const pio_image_t *image) {
    return (struct pio_program){.instructions=image->code,.length=image->length,.origin=-1};
}
const char *compute_error(compute_status_t s) {
    switch(s) {
        case COMPUTE_OK:return "ok";
        case COMPUTE_BAD_ARG:return "invalid argument";
        case COMPUTE_BUSY:return "resource busy (stop or unload first)";
        case COMPUTE_EMPTY:return "state machine has no program / is stopped";
        case COMPUTE_NO_SPACE:return "not enough contiguous PIO instruction memory";
        case COMPUTE_TIMEOUT:return "timeout";
        case COMPUTE_NO_DMA:return "no DMA channel available";
        case COMPUTE_CANCELLED:return "cancelled";
        default:return "unknown error";
    }
}
const compute_sm_t *compute_info(unsigned id) { return valid(id)?&sms[id]:NULL; }
void compute_init(void) {
    memset(sms,0,sizeof sms);
    memset(jobs,0,sizeof jobs);
    for(unsigned id=0;id<COMPUTE_SMS;++id) {
        pio_sm_claim(block_for(id),local_sm(id));
        pio_sm_set_enabled(block_for(id),local_sm(id),false);
    }
}
compute_status_t compute_load(unsigned id,const char *name,const pio_image_t *image) {
    if(!valid(id)||!name||!*name||strlen(name)>=COMPUTE_NAME_MAX||!image||
       image->length<1||image->length>32||image->wrap_target>image->wrap||image->wrap>=image->length)
        return COMPUTE_BAD_ARG;
    if(sms[id].loaded||jobs[id].info.state!=JOB_FREE) return COMPUTE_BUSY;
    /* JMP words must hold local addresses for relocation performed by SDK. */
    for(unsigned i=0;i<image->length;++i)
        if((image->code[i]&0xe000u)==0 && (image->code[i]&31u)>=image->length)
            return COMPUTE_BAD_ARG;
    PIO pio=block_for(id);
    int offset=-1;
    /* Identical instruction sequences share a single resident program per block.
       Wrap configuration belongs to each SM and need not match. */
    for(unsigned i=id/4*4;i<id/4*4+4;++i)
        if(sms[i].loaded&&sms[i].image.length==image->length&&
           !memcmp(sms[i].image.code,image->code,image->length*sizeof(uint16_t))) {
            offset=sms[i].offset; break;
        }
    if(offset<0) {
        struct pio_program program=program_for(image);
        if(!pio_can_add_program(pio,&program)) return COMPUTE_NO_SPACE;
        offset=pio_add_program(pio,&program);
        if(offset<0||offset+image->length>32) return COMPUTE_NO_SPACE;
    }
    compute_sm_t *s=&sms[id];
    *s=(compute_sm_t){.loaded=true,.offset=(uint8_t)offset,.shift_right=true,
         .divider=1.0f,.pull_threshold=32,.push_threshold=32,.image=*image};
    strcpy(s->name,name);
    return COMPUTE_OK;
}
static void release_pins(compute_sm_t *s) {
    for(unsigned i=0;i<s->pin_count;++i) {
        gpio_init(s->pin_base+i);
        gpio_set_dir(s->pin_base+i,GPIO_IN);
    }
    s->pin_count=0; s->pin_base=0;
}
compute_status_t compute_stop(unsigned id) {
    if(!valid(id)) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(job_running(id)) return COMPUTE_BUSY;
    pio_sm_set_enabled(block_for(id),local_sm(id),false);
    sms[id].running=false;
    return COMPUTE_OK;
}
compute_status_t compute_unload(unsigned id) {
    if(!valid(id)) return COMPUTE_BAD_ARG;
    compute_sm_t *s=&sms[id];
    if(!s->loaded) return COMPUTE_EMPTY;
    if(jobs[id].info.state!=JOB_FREE) return COMPUTE_BUSY;
    compute_stop(id);
    pio_sm_clear_fifos(block_for(id),local_sm(id));
    release_pins(s);
    bool shared=false;
    for(unsigned i=id/4*4;i<id/4*4+4;++i)
        if(i!=id && sms[i].loaded && sms[i].offset==s->offset) shared=true;
    if(!shared) {
        struct pio_program program=program_for(&s->image);
        pio_remove_program(block_for(id),&program,s->offset);
    }
    *s=(compute_sm_t){0};
    return COMPUTE_OK;
}
compute_status_t compute_clock(unsigned id,float divider) {
    if(!valid(id)||!isfinite(divider)||divider<1.0f||divider>65536.0f) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(sms[id].running) return COMPUTE_BUSY;
    sms[id].divider=divider; return COMPUTE_OK;
}
compute_status_t compute_shift(unsigned id,bool right,bool autopull,unsigned pull_threshold,bool autopush,unsigned push_threshold) {
    if(!valid(id)||pull_threshold<1||pull_threshold>32||push_threshold<1||push_threshold>32) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(sms[id].running) return COMPUTE_BUSY;
    compute_sm_t *s=&sms[id];
    s->shift_right=right;s->autopull=autopull;s->autopush=autopush;
    s->pull_threshold=(uint8_t)pull_threshold;s->push_threshold=(uint8_t)push_threshold;
    return COMPUTE_OK;
}
static bool allowed_pin(unsigned pin) {
    /* Standard Pico: exclude board-specific GP23,24,25,29. */
    return pin<=22 || (pin>=26&&pin<=28);
}
compute_status_t compute_pins(unsigned id,unsigned base,unsigned count) {
    if(!valid(id)||count>5||base>29) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(sms[id].running) return COMPUTE_BUSY;
    for(unsigned p=base;p<base+count;++p) {
        if(!allowed_pin(p)) return COMPUTE_BAD_ARG;
        for(unsigned j=0;j<COMPUTE_SMS;++j)
            if(j!=id&&sms[j].loaded&&sms[j].pin_count&&
                p>=sms[j].pin_base&&p<sms[j].pin_base+sms[j].pin_count) return COMPUTE_BUSY;
    }
    release_pins(&sms[id]);sms[id].pin_base=(uint8_t)base;sms[id].pin_count=(uint8_t)count;
    return COMPUTE_OK;
}
static void configure(unsigned id) {
    compute_sm_t *s=&sms[id];PIO pio=block_for(id);unsigned sm=local_sm(id);
    pio_sm_config c=pio_get_default_sm_config();
    sm_config_set_wrap(&c,s->offset+s->image.wrap_target,s->offset+s->image.wrap);
    sm_config_set_clkdiv(&c,s->divider);
    sm_config_set_out_shift(&c,s->shift_right,s->autopull,s->pull_threshold);
    sm_config_set_in_shift(&c,s->shift_right,s->autopush,s->push_threshold);
    if(s->pin_count) {
        sm_config_set_out_pins(&c,s->pin_base,s->pin_count);
        sm_config_set_set_pins(&c,s->pin_base,s->pin_count);
        sm_config_set_in_pins(&c,s->pin_base);
        sm_config_set_jmp_pin(&c,s->pin_base);
    } else {
        /* No GPIO mux configured, and no explicit pin outputs. */
        sm_config_set_out_pins(&c,0,0);
        sm_config_set_set_pins(&c,0,0);
    }
    /* Always enter instruction zero, not wrap_target. Supports prologue. */
    pio_sm_init(pio,sm,s->offset,&c);
    pio_sm_exec(pio,sm,pio_encode_set(pio_x,0));
    pio_sm_exec(pio,sm,pio_encode_set(pio_y,0));
    pio_sm_exec(pio,sm,pio_encode_mov(pio_isr,pio_null));
    if(s->pin_count) {
        pio_sm_set_pins_with_mask(pio,sm,0,((1u<<s->pin_count)-1u)<<s->pin_base);
        pio_sm_set_consecutive_pindirs(pio,sm,s->pin_base,s->pin_count,true);
        for(unsigned i=0;i<s->pin_count;++i) pio_gpio_init(pio,s->pin_base+i);
    }
}
compute_status_t compute_start(unsigned id) {
    if(!valid(id)) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(sms[id].running||jobs[id].info.state!=JOB_FREE) return COMPUTE_BUSY;
    configure(id);
    pio_sm_set_enabled(block_for(id),local_sm(id),true);
    sms[id].running=true;
    return COMPUTE_OK;
}
static bool timeout(uint64_t start,uint32_t ms) { return time_us_64()-start>=1000ull*ms; }
compute_status_t compute_put(unsigned id,uint32_t word,uint32_t timeout_ms) {
    if(!valid(id)) return COMPUTE_BAD_ARG;
    if(job_running(id)) return COMPUTE_BUSY;
    if(!sms[id].running) return COMPUTE_EMPTY;
    PIO pio=block_for(id);unsigned sm=local_sm(id);uint64_t t=time_us_64();
    while(pio_sm_is_tx_fifo_full(pio,sm)) {
        if(timeout(t,timeout_ms)) return COMPUTE_TIMEOUT;
        compute_poll();tight_loop_contents();
    }
    pio_sm_put(pio,sm,word);return COMPUTE_OK;
}
compute_status_t compute_get(unsigned id,uint32_t *word,uint32_t timeout_ms) {
    if(!valid(id)||!word) return COMPUTE_BAD_ARG;
    if(job_running(id)) return COMPUTE_BUSY;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    PIO pio=block_for(id);unsigned sm=local_sm(id);uint64_t t=time_us_64();
    while(pio_sm_is_rx_fifo_empty(pio,sm)) {
        if(timeout(t,timeout_ms)) return COMPUTE_TIMEOUT;
        compute_poll();tight_loop_contents();
    }
    *word=pio_sm_get(pio,sm);return COMPUTE_OK;
}
const compute_job_info_t *compute_job_info(unsigned id) {
    return valid(id)?&jobs[id].info:NULL;
}
compute_status_t compute_job_submit(unsigned id,const uint32_t *tx,unsigned ntx,unsigned nrx,uint32_t timeout_ms) {
    if(!valid(id)||ntx>DMA_WORD_MAX||nrx>DMA_WORD_MAX||!nrx||
       (ntx&&!tx)||!timeout_ms) return COMPUTE_BAD_ARG;
    if(!sms[id].loaded) return COMPUTE_EMPTY;
    if(sms[id].running||jobs[id].info.state!=JOB_FREE) return COMPUTE_BUSY;
    int txch=ntx?dma_claim_unused_channel(false):-1;
    if(ntx&&txch<0) return COMPUTE_NO_DMA;
    int rxch=dma_claim_unused_channel(false);
    if(rxch<0) {if(txch>=0)dma_channel_unclaim((unsigned)txch);return COMPUTE_NO_DMA;}
    job_t *j=&jobs[id];
    if(ntx)memcpy(j->tx,tx,ntx*sizeof(uint32_t));
    j->txch=txch;j->rxch=rxch;j->timeout_ms=timeout_ms;
    j->info=(compute_job_info_t){.state=JOB_RUNNING,.status=COMPUTE_OK,.ntx=ntx,.nrx=nrx};
    PIO pio=block_for(id);unsigned sm=local_sm(id);
    configure(id);
    dma_channel_config c=dma_channel_get_default_config((unsigned)rxch);
    channel_config_set_transfer_data_size(&c,DMA_SIZE_32);
    channel_config_set_read_increment(&c,false);channel_config_set_write_increment(&c,true);
    channel_config_set_dreq(&c,pio_get_dreq(pio,sm,false));
    dma_channel_configure((unsigned)rxch,&c,j->rx,&pio->rxf[sm],nrx,false);
    if(txch>=0) {
        c=dma_channel_get_default_config((unsigned)txch);
        channel_config_set_transfer_data_size(&c,DMA_SIZE_32);
        channel_config_set_read_increment(&c,true);channel_config_set_write_increment(&c,false);
        channel_config_set_dreq(&c,pio_get_dreq(pio,sm,true));
        dma_channel_configure((unsigned)txch,&c,&pio->txf[sm],j->tx,ntx,false);
    }
    j->started=time_us_64();
    /* Arm RX before TX, including when a kernel produces output immediately. */
    dma_start_channel_mask(1u<<(unsigned)rxch);
    if(txch>=0)dma_start_channel_mask(1u<<(unsigned)txch);
    pio_sm_set_enabled(pio,sm,true);sms[id].running=true;
    return COMPUTE_OK;
}
static void finish_job(unsigned id,compute_status_t status) {
    job_t *j=&jobs[id];PIO pio=block_for(id);unsigned sm=local_sm(id);
    j->info.elapsed_us=time_us_64()-j->started;
    pio_sm_set_enabled(pio,sm,false);sms[id].running=false;
    if(j->txch>=0) {
        if(status!=COMPUTE_OK)dma_channel_abort((unsigned)j->txch);
        dma_channel_unclaim((unsigned)j->txch);
    }
    if(status!=COMPUTE_OK)dma_channel_abort((unsigned)j->rxch);
    dma_channel_unclaim((unsigned)j->rxch);
    pio_sm_clear_fifos(pio,sm);
    j->info.status=status;j->info.state=status==COMPUTE_OK?JOB_DONE:JOB_FAILED;
}
void compute_poll(void) {
    for(unsigned id=0;id<COMPUTE_SMS;++id) {
        job_t *j=&jobs[id];
        if(j->info.state!=JOB_RUNNING)continue;
        if((j->txch<0||!dma_channel_is_busy((unsigned)j->txch))&&
            !dma_channel_is_busy((unsigned)j->rxch))finish_job(id,COMPUTE_OK);
        else if(timeout(j->started,j->timeout_ms))finish_job(id,COMPUTE_TIMEOUT);
    }
}
compute_status_t compute_job_result(unsigned id,uint32_t *rx,unsigned capacity,unsigned *nrx,uint64_t *elapsed_us) {
    if(!valid(id)||!nrx)return COMPUTE_BAD_ARG;
    compute_poll();
    job_t *j=&jobs[id];
    if(j->info.state==JOB_FREE)return COMPUTE_EMPTY;
    if(j->info.state==JOB_RUNNING)return COMPUTE_BUSY;
    compute_status_t result=j->info.status;
    if(result==COMPUTE_OK&&(!rx||capacity<j->info.nrx))return COMPUTE_BAD_ARG;
    *nrx=result==COMPUTE_OK?j->info.nrx:0;
    if(*nrx)memcpy(rx,j->rx,*nrx*sizeof(uint32_t));
    if(elapsed_us)*elapsed_us=j->info.elapsed_us;
    j->info=(compute_job_info_t){0};
    return result;
}
compute_status_t compute_job_cancel(unsigned id) {
    if(!valid(id))return COMPUTE_BAD_ARG;
    if(jobs[id].info.state==JOB_FREE)return COMPUTE_EMPTY;
    if(job_running(id))finish_job(id,COMPUTE_CANCELLED);
    jobs[id].info=(compute_job_info_t){0};
    return COMPUTE_OK;
}
compute_status_t compute_dma(unsigned id,const uint32_t *tx,unsigned ntx,uint32_t *rx,unsigned nrx,
                            uint32_t timeout_ms,uint64_t *elapsed_us) {
    if(!rx||!nrx)return COMPUTE_BAD_ARG;
    compute_status_t st=compute_job_submit(id,tx,ntx,nrx,timeout_ms);
    if(st!=COMPUTE_OK)return st;
    while(job_running(id)){compute_poll();tight_loop_contents();}
    unsigned actual=0;
    return compute_job_result(id,rx,nrx,&actual,elapsed_us);
}
void compute_reset(void) {
    for(unsigned i=0;i<COMPUTE_SMS;++i) {
        if(jobs[i].info.state!=JOB_FREE)compute_job_cancel(i);
        if(sms[i].loaded)compute_unload(i);
    }
    for(unsigned irq=0;irq<8;++irq) {
        pio_interrupt_clear(pio0,irq);
        pio_interrupt_clear(pio1,irq);
    }
}
