#include "shell.h"
#include "lab.h"
#include "assembler.h"
#include "compute.h"
#include "kernels.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define LINE_MAX_CHARS 1600
#define ARGV_MAX (DMA_WORD_MAX+4)
static char line[LINE_MAX_CHARS];
static char source[ASM_SOURCE_MAX];
static char edit_name[COMPUTE_NAME_MAX];
static char *argv[ARGV_MAX];
static uint32_t tx[DMA_WORD_MAX],rx[DMA_WORD_MAX];
static size_t used,source_used;
static unsigned edit_id;
static bool editing,overflow,skip_lf;
static uint32_t timeout_ms=1000;

static void prompt(void) { fputs(editing?"asm> ":"pionix> ",stdout); }
static void error(const char *msg) { printf("error: %s\n",msg); }
static bool check(compute_status_t status) {
    if(status==COMPUTE_OK) return true;
    error(compute_error(status));return false;
}
static bool number(const char *s,uint32_t *v) {
    if(parse_u32(s,v)) return true;
    error("expected unsigned integer (decimal, 0x hex, 0b binary)");return false;
}
static bool sm_number(const char *str,uint32_t *id) {
    if(!number(str,id)) return false;
    if(*id>=COMPUTE_SMS){error("SM must be 0..7");return false;}return true;
}
static void print_word(uint32_t word) { printf("0x%08" PRIx32 " (%" PRIu32 ")\n",word,word); }
static void load_source(unsigned id,const char *name,const char *text) {
    pio_image_t image;asm_error_t e;
    if(!pio_assemble(text,&image,&e)) {
        printf("assembly error at line %u: %s\n",e.line,e.message);return;
    }
    if(check(compute_load(id,name,&image))) {
        const compute_sm_t *s=compute_info(id);
        printf("loaded %s into SM%u: %u words, offset %u, wrap %u..%u\n",
            s->name,id,s->image.length,s->offset,s->offset+s->image.wrap_target,s->offset+s->image.wrap);
    }
}
static void help(void) {
    puts("PioNix commands:\n"
         "  help | info | reset | clear\n"
         "  kernels                 list built-in programs\n"
         "  source NAME             show built-in assembly\n"
         "  pio list                SM allocation and execution state\n"
         "  pio load SM NAME        load a built-in kernel (stopped)\n"
         "  pio edit SM NAME        paste assembly; .end to load, .abort to cancel\n"
         "  pio dump SM             local opcodes and relocated JMP words\n"
         "  pio start SM            clean-start a loaded kernel\n"
         "  pio stop SM             disable; pins retain last state\n"
         "  pio unload SM           release program and GPIOs\n"
         "  pio clock SM DIV        divider 1..65536 (stopped)\n"
         "  pio pins SM BASE COUNT  reserve 0..5 consecutive output pins (stopped)\n"
         "  pio shift SM right|left AP PULL_T AU PUSH_T\n"
         "      AP/AU=0 or 1, thresholds=1..32 (stopped)\n"
         "  pio put SM WORD         write one TX FIFO word\n"
         "  pio get SM              read one RX FIFO word\n"
         "  dma run SM NOUT WORD... clean-start, stream input, receive NOUT words\n"
         "  dma submit SM NOUT WORD...  run nonblocking job\n"
         "  dma jobs                list async job state\n"
         "  dma result SM           collect result, release job slot\n"
         "  dma cancel SM           abort/discard job\n"
         "  timeout MS              set FIFO/DMA timeout (1..30000)\n"
         "SM 0..3 = PIO0; 4..7 = PIO1. No DMA memory addresses exposed.");
    lab_help();
}
static void show_sms(void) {
    puts("SM  PIO  STATE     OFFSET  WORDS  DIV       NAME");
    for(unsigned i=0;i<COMPUTE_SMS;++i) {
        const compute_sm_t *s=compute_info(i);
        if(!s->loaded) printf("%-3u %-4u %-9s -       -      -         -\n",i,i/4,"FREE");
        else printf("%-3u %-4u %-9s %-7u %-6u %-9.2f %s\n",i,i/4,s->running?"ENABLED":"STOPPED",
                    s->offset,s->image.length,(double)s->divider,s->name);
    }
    for(unsigned b=0;b<2;++b) {
        uint32_t mask=0;
        for(unsigned i=b*4;i<b*4+4;++i) {
            const compute_sm_t *s=compute_info(i);
            if(s->loaded)for(unsigned j=0;j<s->image.length;++j) mask|=1u<<(s->offset+j);
        }
        unsigned n=0;for(unsigned i=0;i<32;++i)n+=(mask>>i)&1u;
        printf("PIO%u instruction memory: %u/32 used (shared code counted once)\n",b,n);
    }
}
static bool is(const char *a,const char *b){return !strcmp(a,b);}
static void pio_command(unsigned argc,char **v) {
    uint32_t id,n,m,ap,au,pt,st;
    if(argc==2&&is(v[1],"list")) {show_sms();return;}
    if(argc<3) {error("usage: pio <command> SM ...");return;}
    if(!sm_number(v[2],&id))return;
    const compute_sm_t *s=compute_info(id);
    if(argc==4&&is(v[1],"load")) {
        const kernel_t *k=kernel_find(v[3]);if(!k){error("unknown built-in kernel");return;}
        load_source(id,k->name,k->source);
    } else if(argc==4&&is(v[1],"edit")) {
        if(s->loaded){error("unload this SM first");return;}
        if(!*v[3]||strlen(v[3])>=sizeof edit_name){error("name must have 1..31 characters");return;}
        strcpy(edit_name,v[3]);edit_id=id;editing=true;source_used=0;source[0]=0;
        puts("Paste PIO assembly. End with .end, cancel with .abort or Ctrl-C.");
    } else if(argc==3&&is(v[1],"dump")) {
        if(!s->loaded){error("SM is empty");return;}
        printf("program %s (wrap %u..%u, entry 0, pins GP%u + %u, shift %s, AP %u/%u AU %u/%u)\n",
            s->name,s->image.wrap_target,s->image.wrap,s->pin_base,s->pin_count,
            s->shift_right?"right":"left",s->autopull,s->pull_threshold,s->autopush,s->push_threshold);
        puts("local address: local word -> physical address: relocated word");
        for(unsigned i=0;i<s->image.length;++i) {
            uint16_t w=s->image.code[i],r=w;
            if((w&0xe000u)==0)r=(uint16_t)(w+s->offset);
            printf("%02u: 0x%04x -> %02u: 0x%04x\n",i,(unsigned)w,i+s->offset,(unsigned)r);
        }
    } else if(argc==3&&is(v[1],"start")) {
        if(check(compute_start(id)))puts("started");
    } else if(argc==3&&is(v[1],"stop")) {
        if(check(compute_stop(id)))puts("stopped");
    } else if(argc==3&&is(v[1],"unload")) {
        if(check(compute_unload(id)))puts("unloaded");
    } else if(argc==4&&is(v[1],"clock")) {
        char *end;errno=0;float div=strtof(v[3],&end);
        if(errno||end==v[3]||*end){error("invalid divider");return;}
        if(check(compute_clock(id,div)))puts("clock configured");
    } else if(argc==5&&is(v[1],"pins")) {
        if(!number(v[3],&n)||!number(v[4],&m))return;
        if(check(compute_pins(id,n,m)))puts("GPIO group configured");
    } else if(argc==8&&is(v[1],"shift")) {
        if(!is(v[3],"right")&&!is(v[3],"left")){error("direction must be right or left");return;}
        if(!number(v[4],&ap)||!number(v[5],&pt)||!number(v[6],&au)||!number(v[7],&st))return;
        if(ap>1||au>1){error("AP/AU must be 0 or 1");return;}
        if(check(compute_shift(id,is(v[3],"right"),ap!=0,pt,au!=0,st)))puts("shift configured");
    } else if(argc==4&&is(v[1],"put")) {
        if(number(v[3],&n)&&check(compute_put(id,n,timeout_ms)))puts("sent");
    } else if(argc==3&&is(v[1],"get")) {
        if(check(compute_get(id,&n,timeout_ms)))print_word(n);
    } else error("invalid PIO syntax; type help");
}
static void command(char *s) {
    unsigned argc=0;
    for(char *p=s;*p;) {
        while(isspace((unsigned char)*p))++p;
        if(!*p)break;
        if(argc==ARGV_MAX){error("too many arguments");return;}
        argv[argc++]=p;
        while(*p&&!isspace((unsigned char)*p))++p;
        if(*p)*p++=0;
    }
    if(!argc)return;
    lab_touch();
    if(lab_command(argc,argv))return;
    if(is(argv[0],"help")&&argc==1)help();
    else if(is(argv[0],"info")&&argc==1)
        printf("PioNix Compute Lab 0.3 | RP2040 | clk_sys=%" PRIu32 " Hz\n"
            "8 PIO SMs | 12 DMA channels | 264 KiB SRAM | USB CDC\n"
            "core 0 monitor; core 1 reserved | FIFO/DMA timeout %" PRIu32 " ms\n",
            clock_get_hz(clk_sys),timeout_ms);
    else if(is(argv[0],"reset")&&argc==1){compute_reset();puts("all PIO resources released");
        lab_status_t st=lab_clock_restore();
        if(st!=LAB_OK)printf("error: stock clock restore failed: %s\n",lab_status_name(st));}
    else if(is(argv[0],"clear")&&argc==1)fputs("\033[2J\033[H",stdout);
    else if(is(argv[0],"kernels")&&argc==1) {
        for(size_t i=0;i<kernel_count;++i)printf("%-10s %s\n",kernels[i].name,kernels[i].description);
    } else if(is(argv[0],"source")&&argc==2) {
        const kernel_t *k=kernel_find(argv[1]);if(k)fputs(k->source,stdout);else error("unknown kernel");
    } else if(is(argv[0],"pio"))pio_command(argc,argv);
    else if(is(argv[0],"timeout")&&argc==2) {
        uint32_t ms;if(!number(argv[1],&ms))return;
        if(!ms||ms>30000){error("timeout must be 1..30000 ms");return;}
        timeout_ms=ms;puts("timeout set");
    } else if(is(argv[0],"dma")&&argc==2&&is(argv[1],"jobs")) {
        compute_poll();
        puts("SM  STATE    TX   RX    TIME(us)");
        static const char *names[]={"FREE","RUNNING","DONE","FAILED"};
        for(unsigned id=0;id<COMPUTE_SMS;++id) {
            const compute_job_info_t *j=compute_job_info(id);
            if(j->state!=JOB_FREE)printf("%-3u %-8s %-4u %-5u %" PRIu64 " %s\n",
                id,names[j->state],j->ntx,j->nrx,j->elapsed_us,
                j->state==JOB_FAILED?compute_error(j->status):"");
        }
    } else if(is(argv[0],"dma")&&argc==3&&is(argv[1],"cancel")) {
        uint32_t id;if(sm_number(argv[2],&id)&&check(compute_job_cancel(id)))puts("discarded job");
    } else if(is(argv[0],"dma")&&argc==3&&is(argv[1],"result")) {
        uint32_t id;unsigned actual=0;uint64_t elapsed=0;
        if(!sm_number(argv[2],&id))return;
        if(check(compute_job_result(id,rx,DMA_WORD_MAX,&actual,&elapsed))) {
            for(unsigned i=0;i<actual;++i)print_word(rx[i]);
            printf("collected %u words, %" PRIu64 " us (includes poll latency)\n",actual,elapsed);
        }
    } else if(is(argv[0],"dma")&&argc>=4&&(is(argv[1],"run")||is(argv[1],"submit"))) {
        uint32_t id,nrx;unsigned ntx=argc-4;
        if(!sm_number(argv[2],&id)||!number(argv[3],&nrx))return;
        if(nrx>DMA_WORD_MAX||ntx>DMA_WORD_MAX||!nrx){error("NOUT must be 1..128; at most 128 input words");return;}
        for(unsigned i=0;i<ntx;++i)if(!number(argv[4+i],&tx[i]))return;
        if(is(argv[1],"submit")) {
            if(check(compute_job_submit(id,tx,ntx,nrx,timeout_ms)))printf("submitted SM%" PRIu32 " job\n",id);
            return;
        }
        uint64_t elapsed=0;
        compute_status_t result=compute_dma(id,tx,ntx,rx,nrx,timeout_ms,&elapsed);
        if(result!=COMPUTE_OK){check(result);puts("no partial output returned");return;}
        for(unsigned i=0;i<nrx;++i)print_word(rx[i]);
        printf("DMA complete: %u TX, %" PRIu32 " RX, %" PRIu64 " us (includes software overhead)\n",
            ntx,nrx,elapsed);
    } else error("unknown command or incorrect arguments; type help");
}
static void submit(void) {
    if(overflow){error("line too long; discarded"); if(editing){editing=false;puts("editor aborted");}}
    else {
        line[used]=0;
        if(editing) {
            if(is(line,".abort")){editing=false;puts("cancelled");}
            else if(is(line,".end")){editing=false;load_source(edit_id,edit_name,source);}
            else if(used+1+source_used>=sizeof source||used>=ASM_LINE_MAX){
                editing=false;error("assembly source or line too long; editor aborted");
            } else {
                memcpy(source+source_used,line,used);source_used+=used;
                source[source_used++]='\n';source[source_used]=0;
            }
        } else command(line);
    }
    used=0;overflow=false;prompt();
}
void shell_init(void){puts("\nPioNix Compute Lab 0.3 — type help (press Enter if USB just connected)");prompt();}
void shell_poll(void) {
    int c=getchar_timeout_us(1000);
    if(c<0)return;
    if(c=='\n'&&skip_lf){skip_lf=false;return;}
    skip_lf=false;
    if(c=='\r'||c=='\n') {
        skip_lf=c=='\r';putchar('\n');submit();
    } else if(c==3) {
        used=0;overflow=false;editing=false;puts("^C");prompt();
    } else if(c==8||c==127) {
        if(used&&!overflow){--used;fputs("\b \b",stdout);}
    } else if(c>=32&&c<=126) {
        if(used+1>=sizeof line)overflow=true;
        else if(!overflow){line[used++]=(char)c;putchar(c);}
    } else if(c=='\t') {
        if(used+1>=sizeof line)overflow=true;
        else if(!overflow){line[used++]=' ';putchar(' ');}
    }
}
