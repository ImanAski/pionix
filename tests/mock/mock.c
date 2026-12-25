/* Host-only behavioral mock. Limited to built-in arithmetic kernels.
   Not a timing-accurate PIO emulator or a replacement for target tests. */
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/clocks.h"
#include "pico/stdlib.h"
#include "mock.h"
#include <assert.h>
#include <string.h>

typedef struct {uint32_t a[4];unsigned n;} fifo;
typedef struct { bool claimed,enabled; unsigned pc; uint32_t x,y,isr,osr; pio_sm_config c; fifo tx,rx; } sm_state;
typedef struct { uint32_t mask;uint16_t imem[32];sm_state sm[4]; } block;
typedef struct {bool claimed,busy;const volatile uint32_t *r;volatile uint32_t *w; unsigned remain;dma_channel_config c;} ch;
static pio_hw_t hw[2];
PIO pio0=&hw[0],pio1=&hw[1];
static block b[2];
static ch channels[12];
static uint64_t ticks;
static unsigned bi(PIO p){assert(p==pio0||p==pio1);return p==pio0?0:1;}
static sm_state *state(PIO p,unsigned s){assert(s<4);return &b[bi(p)].sm[s];}
static void put(fifo *q,uint32_t w){assert(q->n<4);q->a[q->n++]=w;}
static uint32_t get(fifo *q){assert(q->n);uint32_t w=q->a[0];--q->n;memmove(q->a,q->a+1,q->n*sizeof(uint32_t));return w;}
static uint32_t mask(unsigned n,unsigned offset){return (n==32?UINT32_MAX:((1u<<n)-1u))<<offset;}
void mock_reset(void){memset(b,0,sizeof b);memset(channels,0,sizeof channels);ticks=0;}
unsigned mock_dma_claimed(void){unsigned n=0;for(unsigned i=0;i<12;i++)n+=channels[i].claimed;return n;}
uint32_t mock_memory_mask(unsigned i){return b[i].mask;}
void pio_sm_claim(PIO p,uint s){assert(!state(p,s)->claimed);state(p,s)->claimed=true;}
static int find(PIO p,const pio_program_t *prog){for(int off=32-prog->length;off>=0;--off)if(!(b[bi(p)].mask&mask(prog->length,(unsigned)off)))return off;return -1;}
bool pio_can_add_program(PIO p,const pio_program_t *prog){return find(p,prog)>=0;}
int pio_add_program(PIO p,const pio_program_t *prog){
    int off=find(p,prog);assert(off>=0);
    block *v=&b[bi(p)];v->mask|=mask(prog->length,(unsigned)off);
    for(unsigned i=0;i<prog->length;++i){uint16_t w=prog->instructions[i];v->imem[off+i]=(uint16_t)(w+((w&0xe000)==0?off:0));}
    return off;
}
void pio_remove_program(PIO p,const pio_program_t *prog,uint off){
    uint32_t m=mask(prog->length,off);assert((b[bi(p)].mask&m)==m);b[bi(p)].mask&=~m;
}
pio_sm_config pio_get_default_sm_config(void){return(pio_sm_config){.wrap=31,.right=true,.pt=32,.st=32,.div=1};}
void sm_config_set_wrap(pio_sm_config *c,uint t,uint w){assert(t<=w&&w<32);c->wrap_target=t;c->wrap=w;}
void sm_config_set_clkdiv(pio_sm_config *c,float d){c->div=d;}
void sm_config_set_out_shift(pio_sm_config *c,bool r,bool ap,uint t){c->right=r;c->ap=ap;c->pt=t;}
void sm_config_set_in_shift(pio_sm_config *c,bool r,bool au,uint t){c->right=r;c->au=au;c->st=t;}
void sm_config_set_out_pins(pio_sm_config *c,uint x,uint n){(void)c;(void)x;(void)n;}
void sm_config_set_set_pins(pio_sm_config *c,uint x,uint n){(void)c;(void)x;(void)n;}
void sm_config_set_in_pins(pio_sm_config *c,uint x){(void)c;(void)x;}
void sm_config_set_jmp_pin(pio_sm_config *c,uint x){(void)c;(void)x;}
void pio_sm_init(PIO p,uint s,uint pc,const pio_sm_config *c){sm_state *m=state(p,s);*m=(sm_state){.claimed=true,.pc=pc,.c=*c};}
void pio_sm_set_enabled(PIO p,uint s,bool enable){state(p,s)->enabled=enable;}
void pio_sm_clear_fifos(PIO p,uint s){state(p,s)->tx.n=state(p,s)->rx.n=0;}
void pio_gpio_init(PIO p,uint s){(void)p;(void)s;}
void pio_sm_set_pins_with_mask(PIO p,uint s,uint32_t v,uint32_t m){(void)p;(void)s;(void)v;(void)m;}
void pio_sm_set_consecutive_pindirs(PIO p,uint s,uint base,uint n,bool out){(void)p;(void)s;(void)base;(void)n;(void)out;}
bool pio_sm_is_tx_fifo_full(PIO p,uint s){return state(p,s)->tx.n==4;}
bool pio_sm_is_rx_fifo_empty(PIO p,uint s){return state(p,s)->rx.n==0;}
void pio_sm_put(PIO p,uint s,uint32_t w){put(&state(p,s)->tx,w);}
uint32_t pio_sm_get(PIO p,uint s){return get(&state(p,s)->rx);}
uint pio_get_dreq(PIO p,uint s,bool tx){return bi(p)*8+(tx?0:4)+s;}
void pio_interrupt_clear(PIO p,uint n){(void)p;(void)n;}
void gpio_init(unsigned n){(void)n;}
void gpio_set_dir(unsigned n,bool out){(void)n;(void)out;}
static uint32_t reg_get(sm_state *m,unsigned i){switch(i){case 1:return m->x;case 2:return m->y;case 3:return 0;case 6:return m->isr;case 7:return m->osr;default:return 0;}}
static void reg_set(sm_state *m,unsigned i,uint32_t x){switch(i){case 1:m->x=x;break;case 2:m->y=x;break;case 6:m->isr=x;break;case 7:m->osr=x;break;default:break;}}
static uint32_t reverse(uint32_t x){uint32_t y=0;for(unsigned i=0;i<32;++i){y=(y<<1)|(x&1u);x>>=1;}return y;}
static void execute(sm_state *m,uint16_t w,bool forced) {
    unsigned major=w>>13, dst=(w>>5)&7,n=w&31u;
    unsigned next=m->pc==m->c.wrap?m->c.wrap_target:(m->pc+1)&31u;
    if(major==0) {
        bool jump=false;
        switch(dst){case 0:jump=true;break;case 1:jump=!m->x;break;case 2:jump=m->x--!=0;break;
            case 3:jump=!m->y;break;case 4:jump=m->y--!=0;break;case 5:jump=m->x!=m->y;break;default:break;}
        if(jump)next=n;
    } else if(major==3) {
        if(!n)n=32;
        uint32_t val=m->c.right?(m->osr&mask(n,0)):(n==32?m->osr:m->osr>>(32-n));
        m->osr=n==32?0:m->c.right?m->osr>>n:m->osr<<n;
        reg_set(m,dst,val);
    } else if(major==4) {
        if(w&0x80){if(!m->tx.n)return;m->osr=get(&m->tx);}
        else {if(m->rx.n==4)return;put(&m->rx,m->isr);m->isr=0;}
    } else if(major==5) {
        uint32_t v=reg_get(m,w&7u);
        if(((w>>3)&3u)==1)v=~v;
        if(((w>>3)&3u)==2)v=reverse(v);
        reg_set(m,dst,v);
    } else if(major==7)reg_set(m,dst,n);
    else if(major==1)return; /* WAIT stalls in this mock */
    else assert(!"instruction not implemented in host mock");
    if(!forced)m->pc=next;
}
void pio_sm_exec(PIO p,uint s,uint w){execute(state(p,s),(uint16_t)w,true);}
int dma_claim_unused_channel(bool panic){for(unsigned i=0;i<12;++i)if(!channels[i].claimed){channels[i]=(ch){.claimed=true};return (int)i;}assert(!panic);return -1;}
void dma_channel_unclaim(unsigned n){assert(channels[n].claimed&&!channels[n].busy);channels[n]=(ch){0};}
dma_channel_config dma_channel_get_default_config(unsigned n){assert(channels[n].claimed);return(dma_channel_config){0};}
void channel_config_set_transfer_data_size(dma_channel_config *c,unsigned sz){(void)c;assert(sz==DMA_SIZE_32);}
void channel_config_set_read_increment(dma_channel_config *c,bool inc){c->ri=inc;}
void channel_config_set_write_increment(dma_channel_config *c,bool inc){c->wi=inc;}
void channel_config_set_dreq(dma_channel_config *c,unsigned d){c->dreq=d;}
void dma_channel_configure(unsigned i,const dma_channel_config *c,volatile void *w,const volatile void *r,uint32_t n,bool start){
    assert(channels[i].claimed);channels[i]=(ch){.claimed=true,.busy=start,.r=r,.w=w,.remain=n,.c=*c};
}
void dma_start_channel_mask(uint32_t m){for(unsigned i=0;i<12;++i)if(m&(1u<<i)){assert(channels[i].claimed);channels[i].busy=channels[i].remain!=0;}}
bool dma_channel_is_busy(unsigned i){return channels[i].busy;}
void dma_channel_abort(unsigned i){channels[i].busy=false;}
void mock_advance(unsigned steps){
    while(steps--){
        ticks+=10;
        for(unsigned i=0;i<12;++i){
            ch *c=&channels[i];if(!c->busy)continue;
            unsigned d=c->c.dreq,block_id=d/8,sm=d%4;bool tx=(d%8)<4;
            assert(block_id<2);
            sm_state *m=&b[block_id].sm[sm];
            if(tx){assert(c->w==&hw[block_id].txf[sm]);if(m->tx.n==4)continue;put(&m->tx,*c->r);}
            else {assert(c->r==&hw[block_id].rxf[sm]);if(!m->rx.n)continue;*c->w=get(&m->rx);}
            if(c->c.ri)++c->r;
            if(c->c.wi)++c->w;
            if(!--c->remain)c->busy=false;
        }
        for(unsigned k=0;k<2;++k)for(unsigned s=0;s<4;++s){
            sm_state *m=&b[k].sm[s];if(m->enabled)execute(m,b[k].imem[m->pc],false);
        }
    }
}
void mock_add_time(uint64_t us){ticks+=us;}
uint64_t time_us_64(void){return ticks;}
void tight_loop_contents(void){mock_advance(1);}
uint32_t clock_get_hz(unsigned clk){(void)clk;return 125000000u;}
bool stdio_init_all(void){return true;}
int getchar_timeout_us(uint32_t timeout){(void)timeout;mock_advance(1);return getchar();}
