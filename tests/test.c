#include "assembler.h"
#include "kernels.h"
#include "compute.h"
#include "mock.h"
#include "hardware/dma.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static pio_image_t assemble(const char *source){
    pio_image_t p;asm_error_t e;
    if(!pio_assemble(source,&p,&e)){fprintf(stderr,"asm line %u: %s\n",e.line,e.message);assert(0);}
    return p;
}
static void invalid(const char *source){
    pio_image_t p=assemble("nop"),before=p;asm_error_t e;
    assert(!pio_assemble(source,&p,&e));assert(e.message[0]);assert(!memcmp(&before,&p,sizeof p));
}
static uint32_t popcount(uint32_t v){uint32_t n=0;while(v){n+=v&1u;v>>=1;}return n;}
static uint32_t reverse(uint32_t v){uint32_t r=0;for(unsigned i=0;i<32;++i){r=r*2+(v&1);v>>=1;}return r;}
static void assembler_tests(void){
    uint32_t n;
    assert(parse_u32("4294967295",&n)&&n==UINT32_MAX);
    assert(parse_u32("0xFf",&n)&&n==255);
    assert(parse_u32("0b101",&n)&&n==5);
    assert(parse_u32("08",&n)&&n==8);
    assert(!parse_u32("4294967296",&n)&&!parse_u32("-1",&n)&&!parse_u32("0x",&n)&&!parse_u32("0b2",&n)&&!parse_u32("1a",&n));
    pio_image_t p=assemble(".program sample\r\n; comment\nset x,31\n.wrap_target\n"
        "here: pull block\nmov isr, ::osr\nout x, 32\nin null, 1\nwait 1 irq 2 rel\n"
        "irq clear 3 rel\njmp x-- here [3]\npush iffull noblock\n.wrap\n");
    const uint16_t expected[]={0xe03f,0x80a0,0xa0d7,0x6020,0x4061,0x20d2,0xc053,0x0341,0x8040};
    assert(p.length==sizeof expected/sizeof expected[0]&&p.wrap_target==1&&p.wrap==8);
    assert(!memcmp(p.code,expected,sizeof expected));
    p=assemble("jmp next\nnext: nop");assert(p.code[0]==1&&p.code[1]==0xa042);
    invalid("");invalid("jmp nowhere");invalid("jmp 32");invalid("set y, 32");
    invalid("out x, 0");invalid("mov isr, bad");invalid("nop [32]");invalid("nop [3] bad");
    invalid(".side_set 1\nnop");invalid("label: nop\nlabel: nop");invalid("wait 1 irq 8");
    invalid("irq set");invalid("pull block noblock");invalid(".wrap\nnop");invalid("nop\n.wrap\n.wrap_target\nnop");
    char long_source[500]="";
    for(unsigned i=0;i<32;++i)strcat(long_source,"nop\n");
    assert(assemble(long_source).length==32);strcat(long_source,"nop\n");invalid(long_source);
    for(size_t i=0;i<kernel_count;++i)assert(assemble(kernels[i].source).length>0);
    puts("PASS assembler: encoding, labels, wraps, numeric syntax, bounds, rejection, built-ins");
}
static void load(unsigned id,const char *name){const kernel_t *k=kernel_find(name);assert(k);pio_image_t p=assemble(k->source);assert(compute_load(id,name,&p)==COMPUTE_OK);}
static void runtime_tests(void){
    mock_reset();compute_init();
    assert(compute_start(8)==COMPUTE_BAD_ARG);
    assert(compute_start(0)==COMPUTE_EMPTY);
    load(0,"echo");load(1,"echo");
    unsigned off=compute_info(0)->offset;
    assert(off==compute_info(1)->offset);
    assert(compute_unload(0)==COMPUTE_OK&&mock_memory_mask(0)!=0);
    assert(compute_unload(1)==COMPUTE_OK&&mock_memory_mask(0)==0);
    pio_image_t p=assemble("nop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop");
    assert(compute_load(0,"large",&p)==COMPUTE_OK);
    p.code[0]=0xe021;
    assert(compute_load(1,"other",&p)==COMPUTE_NO_SPACE);
    assert(compute_unload(0)==COMPUTE_OK);
    load(0,"echo");load(4,"invert");
    assert(compute_pins(0,2,4)==COMPUTE_OK);
    assert(compute_pins(4,4,2)==COMPUTE_BUSY);
    assert(compute_pins(4,23,1)==COMPUTE_BAD_ARG);
    assert(compute_pins(0,0,0)==COMPUTE_OK);
    assert(compute_pins(4,4,2)==COMPUTE_OK);
    assert(compute_pins(4,0,0)==COMPUTE_OK);
    assert(compute_clock(0,0)==COMPUTE_BAD_ARG);
    assert(compute_clock(0,2.5f)==COMPUTE_OK);
    assert(compute_shift(0,true,false,0,false,32)==COMPUTE_BAD_ARG);
    assert(compute_start(0)==COMPUTE_OK);
    assert(compute_clock(0,2)==COMPUTE_BUSY);
    assert(compute_put(0,123,100)==COMPUTE_OK);
    uint32_t out=0;assert(compute_get(0,&out,100)==COMPUTE_OK&&out==123);
    assert(compute_stop(0)==COMPUTE_OK);
    assert(compute_get(0,&out,1)==COMPUTE_TIMEOUT);
    uint32_t in[128],rx[128];
    uint32_t seed=0xdeadbeef;
    for(unsigned i=0;i<128;++i){seed=seed*1664525u+1013904223u;in[i]=seed;}
    in[0]=0;in[1]=UINT32_MAX;in[2]=0x80000000u;
    assert(compute_job_submit(0,in,128,128,1000)==COMPUTE_OK);
    assert(compute_job_submit(4,in,128,128,1000)==COMPUTE_OK);
    assert(mock_dma_claimed()==4);
    assert(compute_stop(0)==COMPUTE_BUSY&&compute_unload(0)==COMPUTE_BUSY);
    unsigned count=0;uint64_t elapsed=0;
    assert(compute_job_result(4,rx,128,&count,&elapsed)==COMPUTE_BUSY);
    mock_advance(1000);compute_poll();
    assert(mock_dma_claimed()==0);
    assert(compute_job_result(0,rx,127,&count,&elapsed)==COMPUTE_BAD_ARG);
    assert(compute_job_result(0,rx,128,&count,&elapsed)==COMPUTE_OK&&count==128);
    assert(!memcmp(rx,in,sizeof in));
    assert(compute_job_result(4,rx,128,&count,&elapsed)==COMPUTE_OK);
    for(unsigned i=0;i<128;++i)assert(rx[i]==~in[i]);
    load(1,"reverse");load(2,"popcount");load(5,"add8");
    assert(compute_dma(1,in,128,rx,128,1000,&elapsed)==COMPUTE_OK);
    for(unsigned i=0;i<128;++i)assert(rx[i]==reverse(in[i]));
    assert(compute_dma(2,in,128,rx,128,1000,&elapsed)==COMPUTE_OK);
    for(unsigned i=0;i<128;++i)assert(rx[i]==popcount(in[i]));
    assert(compute_dma(5,in,128,rx,128,1000,&elapsed)==COMPUTE_OK);
    for(unsigned i=0;i<128;++i)assert(rx[i]==(in[i]&255u)+((in[i]>>8)&255u));
    /* RX expects more than TX can produce; timeout and cleanup. */
    assert(compute_dma(0,in,1,rx,2,1,&elapsed)==COMPUTE_TIMEOUT);
    assert(mock_dma_claimed()==0&&!compute_info(0)->running);
    assert(compute_dma(0,in,1,rx,1,100,&elapsed)==COMPUTE_OK&&rx[0]==in[0]);
    assert(compute_job_submit(4,in,1,2,1000)==COMPUTE_OK);
    assert(compute_job_cancel(4)==COMPUTE_OK&&mock_dma_claimed()==0);
    /* Exhaust DMA channels and ensure a partial claim rolls back. */
    int chans[11];for(unsigned i=0;i<11;++i){chans[i]=dma_claim_unused_channel(false);assert(chans[i]>=0);}
    assert(compute_job_submit(0,in,1,1,100)==COMPUTE_NO_DMA&&mock_dma_claimed()==11);
    for(unsigned i=0;i<11;++i)dma_channel_unclaim((unsigned)chans[i]);
    assert(compute_job_submit(0,in,1,2,100)==COMPUTE_OK);
    compute_reset();
    assert(!mock_dma_claimed()&&!mock_memory_mask(0)&&!mock_memory_mask(1));
    for(unsigned i=0;i<8;++i)assert(!compute_info(i)->loaded&&compute_job_info(i)->state==JOB_FREE);
    puts("PASS runtime (mock): program dedup/relocation, exhaustion, GPIO conflicts, FIFO,");
    puts("     parallel DMA, all five compute kernels, timeout, cancellation, rollback, reset");
}
int main(void){assembler_tests();runtime_tests();puts("All host tests passed.");return 0;}
