#include "lab.h"
#include "lab_hw.h"
#include "compute.h"
#include "assembler.h"
#include "kernels.h"
#include "pico/stdlib.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define WORDS 128u
#define COPY_WORDS 2048u
#define IDLE_LEASE_US 30000000ull
#define STAGE_CLOCK 1u
#define STAGE_IDLE 2u
#define STAGE_BENCH_BASE 10u
static uint32_t stock_khz;
static bool unlocked,armed,active,experiment,had_recovery;
static uint32_t recovery_khz,recovery_stage,recovery_seed;
static uint64_t touched,last_sensor,unlock_time;
static uint32_t input[WORDS],output[WORDS];
static uint32_t copy_src[COPY_WORDS],copy_dst[COPY_WORDS];
static volatile uint32_t ram[COPY_WORDS];
static const char *const tests[]={"cpu.integer","cpu.popcount","pio.echo","pio.invert",
    "pio.reverse","pio.popcount","pio.add8","dma.copy","sram.march"};
enum { T_CPU_INT,T_CPU_POP,T_PIO_ECHO,T_PIO_INV,T_PIO_REV,T_PIO_POP,T_PIO_ADD,T_DMA,T_RAM };
const char *const *lab_tests(unsigned *n){*n=sizeof tests/sizeof tests[0];return tests;}
const char *lab_status_name(lab_status_t s){
    static const char *const names[]={"pass","invalid","locked","busy","pll_rejected","thermal_stop","io_failure","mismatch"};
    return (unsigned)s<sizeof names/sizeof names[0]?names[s]:"unknown";
}
static void marker(uint32_t khz,uint32_t stage,uint32_t seed) {
    /* 0..3 reserved by Lab; SDK reserves its own markers in 4..7. */
    lab_hw_scratch_write(0,0);
    lab_hw_scratch_write(1,khz);
    lab_hw_scratch_write(2,stage);
    lab_hw_scratch_write(3,seed);
    lab_hw_scratch_write(0,LAB_WATCHDOG_MAGIC);
    if(!armed){lab_hw_watchdog_arm();armed=true;}
    lab_hw_watchdog_feed();
}
static void clear_marker(void){
    lab_hw_watchdog_disable();armed=false;lab_hw_scratch_write(0,0);
}
void lab_init(void){
    had_recovery=lab_hw_watchdog_reset()&&lab_hw_scratch_read(0)==LAB_WATCHDOG_MAGIC;
    recovery_khz=lab_hw_scratch_read(1);recovery_stage=lab_hw_scratch_read(2);recovery_seed=lab_hw_scratch_read(3);
    clear_marker();
    stock_khz=lab_hw_clock_khz();
    unlocked=active=experiment=false;
    touched=last_sensor=time_us_64();
    lab_hw_init();
}
uint32_t lab_stock_khz(void){return stock_khz;}
bool lab_recovery(uint32_t *khz,uint32_t *stage,uint32_t *seed){
    if(khz)*khz=recovery_khz;
    if(stage)*stage=recovery_stage;
    if(seed)*seed=recovery_seed;
    return had_recovery;
}
static bool idle(void){
    for(unsigned i=0;i<COMPUTE_SMS;++i)
        if(compute_info(i)->running||compute_job_info(i)->state!=JOB_FREE)return false;
    return true;
}
static bool temp_ok(int32_t t){return t!=INT32_MIN&&t<LAB_TEMP_LIMIT_MC;}
void lab_touch(void){touched=time_us_64();}
void lab_unlock(void){unlocked=true;lab_touch();unlock_time=touched;}
lab_status_t lab_clock_set(uint32_t khz){
    bool permission=unlocked&&time_us_64()-unlock_time<IDLE_LEASE_US;
    unlocked=false;
    if(khz<48000u||khz>LAB_CAP_KHZ)return LAB_BAD_ARG;
    if(!idle())return LAB_BUSY;
    if(khz>LAB_RATED_KHZ&&!permission)return LAB_LOCKED;
    if(!lab_hw_clock_possible(khz))return LAB_PLL;
    marker(khz,STAGE_CLOCK,0);
    if(khz>LAB_RATED_KHZ&&!temp_ok(lab_hw_temp_mc())){
        if(active)marker(lab_hw_clock_khz(),STAGE_IDLE,0);else clear_marker();
        return LAB_THERMAL;
    }
    if(!lab_hw_set_khz(khz)){
        if(active)marker(lab_hw_clock_khz(),STAGE_IDLE,0);else clear_marker();
        return LAB_PLL;
    }
    active=khz>LAB_RATED_KHZ;
    lab_touch();last_sensor=touched;
    if(active)marker(khz,STAGE_IDLE,0);else clear_marker();
    return LAB_OK;
}
lab_status_t lab_clock_restore(void){
    unlocked=false;
    if(!idle())return LAB_BUSY;
    if(lab_hw_clock_khz()==stock_khz){active=false;clear_marker();return LAB_OK;}
    return lab_clock_set(stock_khz);
}
/* Clock fault handling is deliberately destructive to active compute jobs.
   Never change clocks while they are active. */
static void emergency_restore(void){
    compute_reset();
    lab_status_t st=lab_clock_restore();
    if(st!=LAB_OK){
        /* Keep watchdog marker and deliberately stop feeding it; reboot to SDK defaults.
           Avoid an infinite busy wait with interrupts disabled. */
        marker(lab_hw_clock_khz(),STAGE_CLOCK,0);
        for(;;)tight_loop_contents();
    }
}
void lab_poll(void){
    uint64_t now=time_us_64();
    if(unlocked&&now-unlock_time>=IDLE_LEASE_US)unlocked=false;
    if(!active||experiment)return;
    if(now-touched>=IDLE_LEASE_US){
        emergency_restore();
        puts("\nLAB_NOTICE clock lease expired; restored stock, cleared PIO resources");
        return;
    }
    if(now-last_sensor>=1000000ull){
        last_sensor=now;
        if(!temp_ok(lab_hw_temp_mc())){
            emergency_restore();
            puts("\nLAB_NOTICE thermal stop; restored stock, cleared PIO resources");
            return;
        }
    }
    lab_hw_watchdog_feed();
}
static uint32_t random_word(uint32_t *s){
    /* LCG includes zero as a valid reproducible seed. */
    *s=*s*1664525u+1013904223u;return *s;
}
static uint32_t pop_ref(uint32_t x){uint32_t n=0;for(unsigned i=0;i<32;++i){n+=x&1u;x>>=1;}return n;}
static uint32_t pop_fast(uint32_t x){x-=(x>>1)&0x55555555u;x=(x&0x33333333u)+((x>>2)&0x33333333u);
    x=(x+(x>>4))&0x0f0f0f0fu;return (x*0x01010101u)>>24;}
static uint32_t mul_ref(uint32_t a,uint32_t b){
    uint32_t result=0;
    for(unsigned i=0;i<32;++i){if(b&1u)result+=a;a<<=1;b>>=1;}
    return result;
}
static uint32_t rev_ref(uint32_t x){uint32_t r=0;for(unsigned i=0;i<32;++i){r=(r<<1)|(x&1u);x>>=1;}return r;}
static uint32_t expected(unsigned t,uint32_t x){
    switch(t){
        case T_PIO_ECHO:return x;
        case T_PIO_INV:return ~x;
        case T_PIO_REV:return rev_ref(x);
        case T_PIO_ADD:return (x&255u)+((x>>8)&255u);
        case T_CPU_POP:case T_PIO_POP:return pop_ref(x);
        default:return mul_ref(x,0x9e3779b9u);
    }
}
/* Independent host-verifiable fingerprint of three actual output samples
   per lane/pass, in addition to full on-device word-by-word verification. */
static void signature(lab_result_t *r,uint32_t a,uint32_t b,uint32_t c){
    r->signature=(r->signature^a)*16777619u;
    r->signature=(r->signature^b)*16777619u;
    r->signature=(r->signature^c)*16777619u;
}
static const char *kernel_name(unsigned t){static const char *const names[]={"echo","invert","reverse","popcount","add8"};return names[t-T_PIO_ECHO];}
static bool progress(lab_result_t *r){
    int32_t temp=lab_hw_temp_mc();
    if(temp==INT32_MIN||r->peak_temp_mc==INT32_MIN)r->peak_temp_mc=temp;
    else if(temp>r->peak_temp_mc)r->peak_temp_mc=temp;
    if(!temp_ok(temp)){r->status=LAB_THERMAL;return false;}
    lab_hw_watchdog_feed();return true;
}
static void cleanup(const unsigned *ids,unsigned n){
    for(unsigned i=0;i<n;++i){
        if(compute_job_info(ids[i])->state!=JOB_FREE)compute_job_cancel(ids[i]);
        compute_unload(ids[i]);
    }
}
static bool pio_batch(unsigned t,const unsigned *ids,unsigned n,lab_result_t *r){
    /* Two channels per lane. At most six jobs at once; eight lanes in two waves. */
    for(unsigned first=0;first<n;first+=6){
        unsigned end=first+6<n?first+6:n;
        uint64_t start=time_us_64();
        for(unsigned i=first;i<end;++i)
            if(compute_job_submit(ids[i],input,WORDS,WORDS,500)!=COMPUTE_OK){r->status=LAB_IO;return false;}
        bool waiting=true;
        while(waiting){
            waiting=false;compute_poll();
            for(unsigned i=first;i<end;++i)
                if(compute_job_info(ids[i])->state==JOB_RUNNING)waiting=true;
            if(time_us_64()-start>=1000000ull){r->status=LAB_IO;return false;}
            tight_loop_contents();
        }
        r->work_us+=time_us_64()-start;
        for(unsigned i=first;i<end;++i){
            unsigned count=0;uint64_t elapsed=0;
            if(compute_job_result(ids[i],output,WORDS,&count,&elapsed)!=COMPUTE_OK||count!=WORDS){
                r->status=LAB_IO;return false;
            }
            for(unsigned j=0;j<count;++j)r->errors+=(output[j]!=expected(t,input[j]));
            r->words+=count;
            signature(r,output[0],output[count/2],output[count-1]);
        }
    }
    return true;
}
/* March C- style pattern transitions. Reserved 8KiB only, never live RAM. */
static void march(lab_result_t *r,uint32_t p){
    for(unsigned i=0;i<COPY_WORDS;++i)ram[i]=p;
    for(unsigned i=0;i<COPY_WORDS;++i){r->errors+=(ram[i]!=p);ram[i]=~p;}
    for(unsigned i=0;i<COPY_WORDS;++i){r->errors+=(ram[i]!=~p);ram[i]=p;}
    for(unsigned i=COPY_WORDS;i--;){r->errors+=(ram[i]!=p);ram[i]=~p;}
    for(unsigned i=COPY_WORDS;i--;){r->errors+=(ram[i]!=~p);ram[i]=p;}
    for(unsigned i=0;i<COPY_WORDS;++i)r->errors+=(ram[i]!=p);
    /* address-sensitive check */
    for(unsigned i=0;i<COPY_WORDS;++i)ram[i]=p^(i*0x9e3779b9u);
    for(unsigned i=0;i<COPY_WORDS;++i)r->errors+=(ram[i]!=(p^(i*0x9e3779b9u)));
    r->words+=6ull*COPY_WORDS; /* checked reads; writes not counted */
}
lab_status_t lab_bench(const char *test,uint32_t passes,uint32_t seed,unsigned lanes,lab_result_t *r){
    if(!r)return LAB_BAD_ARG;
    *r=(lab_result_t){.test="unknown",.status=LAB_BAD_ARG,.seed=seed,.passes=passes,.signature=2166136261u,.peak_temp_mc=INT32_MIN};
    unsigned t=0,n=sizeof tests/sizeof tests[0];
    while(t<n&&strcmp(tests[t],test?test:""))++t;
    if(t==n||!passes||passes>LAB_MAX_PASSES||!lanes||lanes>8)return r->status;
    r->test=tests[t];r->configured_khz=lab_hw_clock_khz();
    bool pio=t>=T_PIO_ECHO&&t<=T_PIO_ADD;
    r->lanes=pio?lanes:1;r->parallel=pio&&lanes>6?6:r->lanes;
    if(!idle())return r->status=LAB_BUSY;
    unsigned ids[8],allocated=0;
    if(pio){
        const kernel_t *k=kernel_find(kernel_name(t));pio_image_t image;asm_error_t e;
        if(!k||!pio_assemble(k->source,&image,&e))return r->status=LAB_IO;
        /* Prefer alternating blocks to exercise both instruction memories. */
        for(unsigned candidate=0;candidate<8&&allocated<lanes;++candidate){
            unsigned id=(candidate%2)*4+candidate/2;
            if(compute_info(id)->loaded)continue;
            if(compute_load(id,k->name,&image)==COMPUTE_OK)ids[allocated++]=id;
        }
        if(allocated!=lanes){cleanup(ids,allocated);return r->status=LAB_BUSY;}
    }
    r->status=LAB_OK;experiment=true;
    marker(r->configured_khz,STAGE_BENCH_BASE+t,seed);
    uint64_t begin=time_us_64();
    r->measured_khz=lab_hw_measure_khz();
    uint32_t delta=r->measured_khz>r->configured_khz?
        r->measured_khz-r->configured_khz:r->configured_khz-r->measured_khz;
    if(!r->measured_khz||delta>r->configured_khz/100u)r->status=LAB_IO;
    uint32_t state=seed;
    if(r->status==LAB_OK)progress(r);
    for(uint32_t pass=0;pass<passes&&r->status==LAB_OK;++pass){
        uint64_t start;
        if(pio||t<=T_CPU_POP){
            for(unsigned i=0;i<WORDS;++i)input[i]=random_word(&state);
            input[0]=0;input[1]=UINT32_MAX;input[2]=0x80000000u;
            if(pio){if(!pio_batch(t,ids,allocated,r))break;}
            else{
                start=time_us_64();
                for(unsigned i=0;i<WORDS;++i)output[i]=t==T_CPU_INT?input[i]*0x9e3779b9u:pop_fast(input[i]);
                r->work_us+=time_us_64()-start;
                for(unsigned i=0;i<WORDS;++i)r->errors+=(output[i]!=expected(t,input[i]));
                r->words+=WORDS;
                signature(r,output[0],output[WORDS/2],output[WORDS-1]);
            }
        } else if(t==T_DMA){
            for(unsigned i=0;i<COPY_WORDS;++i){copy_src[i]=random_word(&state);copy_dst[i]=~copy_src[i];}
            start=time_us_64();
            if(!lab_hw_dma_copy(copy_src,copy_dst,COPY_WORDS,500)){r->status=LAB_IO;break;}
            r->work_us+=time_us_64()-start;
            for(unsigned i=0;i<COPY_WORDS;++i)r->errors+=(copy_dst[i]!=copy_src[i]);
            r->words+=COPY_WORDS;
            signature(r,copy_dst[0],copy_dst[COPY_WORDS/2],copy_dst[COPY_WORDS-1]);
        } else {
            start=time_us_64();march(r,random_word(&state));r->work_us+=time_us_64()-start;
            signature(r,ram[0],ram[COPY_WORDS/2],ram[COPY_WORDS-1]);
        }
        ++r->completed;
        if(r->errors){r->status=LAB_MISMATCH;break;}
        if(!progress(r))break;
        tight_loop_contents();
    }
    r->elapsed_us=time_us_64()-begin;
    cleanup(ids,allocated);
    experiment=false;
    lab_touch();
    if(r->status!=LAB_OK&&active)emergency_restore();
    else if(active)marker(lab_hw_clock_khz(),STAGE_IDLE,0);
    else clear_marker();
    return r->status;
}
static void result(const lab_result_t *r){
    printf("LAB_RESULT {\"test\":\"%s\",\"status\":\"%s\",\"seed\":%" PRIu32
        ",\"configured_khz\":%" PRIu32 ",\"measured_khz\":%" PRIu32
        ",\"passes\":%" PRIu32 ",\"completed\":%" PRIu32 ",\"lanes\":%" PRIu32
        ",\"parallel\":%" PRIu32 ",\"signature\":%" PRIu32 ",\"words\":%" PRIu64 ",\"errors\":%" PRIu64
        ",\"work_us\":%" PRIu64 ",\"elapsed_us\":%" PRIu64 ",\"peak_temp_mc\":%" PRId32 "}\n",
        r->test,lab_status_name(r->status),r->seed,r->configured_khz,r->measured_khz,r->passes,
        r->completed,r->lanes,r->parallel,r->signature,r->words,r->errors,r->work_us,r->elapsed_us,r->peak_temp_mc);
}
static void clock_report(void){
    bool own=!armed;
    if(own)marker(lab_hw_clock_khz(),STAGE_CLOCK,0);
    uint32_t measured=lab_hw_measure_khz();
    int32_t temp=lab_hw_temp_mc();
    printf("LAB_CLOCK {\"stock_khz\":%" PRIu32 ",\"configured_khz\":%" PRIu32
        ",\"measured_khz\":%" PRIu32 ",\"temp_mc\":%" PRId32 ",\"unlocked\":%s}\n",
        stock_khz,lab_hw_clock_khz(),measured,temp,unlocked?"true":"false");
    if(own)clear_marker();
}
void lab_help(void){
    puts("  clock info | measure | restore | recovery\n"
         "  clock unlock YES         one-use permission above 133 MHz\n"
         "  clock set MHz            integer MHz, 48..300 (experimental above rating)\n"
         "  temp                     estimated die temperature, millidegrees C\n"
         "  bench list | bench run TEST PASSES [SEED] [LANES]\n"
         "  stress run TEST|all PASSES [SEED] [LANES]\n"
         "  (use tools/lab_runner.py for automated sweeps; no auto voltage changes)");
}
bool lab_command(unsigned argc,char **v){
    if(!argc)return false;
    if(!strcmp(v[0],"clock")){
        lab_status_t st;
        if(argc==2&&(!strcmp(v[1],"info")||!strcmp(v[1],"measure")))clock_report();
        else if(argc==2&&!strcmp(v[1],"recovery"))
            printf("LAB_RECOVERY {\"watchdog\":%s,\"attempt_khz\":%" PRIu32
                ",\"stage\":%" PRIu32 ",\"seed\":%" PRIu32 "}\n",
                had_recovery?"true":"false",had_recovery?recovery_khz:0,
                had_recovery?recovery_stage:0,had_recovery?recovery_seed:0);
        else if(argc==3&&!strcmp(v[1],"unlock")&&!strcmp(v[2],"YES")){
            lab_unlock();puts("Overclock armed for one clock set request. No voltage changes.");
        } else if(argc==2&&!strcmp(v[1],"restore")){
            st=lab_clock_restore();
            if(st!=LAB_OK)printf("error: %s\n",lab_status_name(st));else clock_report();
        } else if(argc==3&&!strcmp(v[1],"set")){
            uint32_t mhz;
            if(!parse_u32(v[2],&mhz)||mhz<48||mhz>300){unlocked=false;puts("error: integer MHz must be 48..300");}
            else {st=lab_clock_set(mhz*1000u);if(st!=LAB_OK)printf("error: %s\n",lab_status_name(st));else clock_report();}
        } else puts("error: clock syntax; type help");
        return true;
    }
    if(!strcmp(v[0],"temp")){
        if(argc==1)clock_report();else puts("error: temp takes no arguments");
        return true;
    }
    if(strcmp(v[0],"bench")&&strcmp(v[0],"stress"))return false;
    unsigned n;const char *const *names=lab_tests(&n);
    if(argc==2&&!strcmp(v[1],"list")){for(unsigned i=0;i<n;++i)puts(names[i]);return true;}
    uint32_t passes=0,seed=1,lanes=4;
    if(argc<4||argc>6||strcmp(v[1],"run")||!parse_u32(v[3],&passes)||
       (argc>=5&&!parse_u32(v[4],&seed))||(argc==6&&!parse_u32(v[5],&lanes))||
       !passes||passes>LAB_MAX_PASSES||!lanes||lanes>8){
        puts("error: bench/stress run TEST PASSES(1..10000) [SEED] [LANES(1..8)]");return true;
    }
    if(!strcmp(v[2],"all")){
        for(unsigned i=0;i<n;++i){
            lab_result_t r;lab_bench(names[i],passes,seed,lanes,&r);result(&r);
            if(r.status!=LAB_OK)break;
        }
    } else{
        lab_result_t r;lab_bench(v[2],passes,seed,lanes,&r);result(&r);
    }
    return true;
}
