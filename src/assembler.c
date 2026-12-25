#include "assembler.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char name[32]; unsigned pc; } label_t;
typedef struct { char text[ASM_LINE_MAX]; unsigned line; } instr_t;
typedef struct {
    label_t labels[32];
    instr_t instructions[PIO_CODE_MAX];
    unsigned nlabels, count, line;
    int wrap_target, wrap;
    asm_error_t *error;
} assembly_t;

bool parse_u32(const char *s, uint32_t *value) {
    if (!s || !*s || !isdigit((unsigned char)*s)) return false;
    int base = 10;
    if (s[0]=='0' && (s[1]=='x'||s[1]=='X')) { base=16; s+=2; }
    else if (s[0]=='0' && (s[1]=='b'||s[1]=='B')) { base=2; s+=2; }
    if (!*s || !isxdigit((unsigned char)*s)) return false;
    for (const char *p=s; *p; ++p) {
        if (base==16 ? !isxdigit((unsigned char)*p) :
            base==2 ? (*p!='0' && *p!='1') : !isdigit((unsigned char)*p)) return false;
    }
    char *end;
    errno=0;
    unsigned long long v=strtoull(s,&end,base);
    if (errno || *end || v>UINT32_MAX) return false;
    *value=(uint32_t)v;
    return true;
}
static bool fail(assembly_t *a, const char *why) {
    if (a->error) {
        a->error->line=a->line;
        snprintf(a->error->message,sizeof a->error->message,"%s",why);
    }
    return false;
}
static char *trim(char *s) {
    while (isspace((unsigned char)*s)) ++s;
    char *end=s+strlen(s);
    while (end>s && isspace((unsigned char)end[-1])) *--end=0;
    return s;
}
static bool identifier(const char *s) {
    if (!(isalpha((unsigned char)*s)||*s=='_')) return false;
    for (++s; *s; ++s) if (!(isalnum((unsigned char)*s)||*s=='_')) return false;
    return true;
}
static int index_of(const char *s, const char *const *items, unsigned count) {
    for (unsigned i=0;i<count;++i) if (items[i] && !strcmp(items[i],s)) return (int)i;
    return -1;
}
static bool scan(assembly_t *a, char *line) {
    char *comment=strchr(line,';');
    char *slash=strstr(line,"//");
    if (slash && (!comment||slash<comment)) comment=slash;
    if (comment) *comment=0;
    char *s=trim(line);
    if (!*s) return true;
    char *colon=strchr(s,':');
    if (colon && colon[1]!=':' && strcspn(s, " \t") >= (size_t)(colon-s)) {
        *colon=0;
        char *name=trim(s);
        if (!identifier(name)||strlen(name)>=sizeof a->labels[0].name) return fail(a,"invalid label");
        for (unsigned i=0;i<a->nlabels;++i) if (!strcmp(a->labels[i].name,name)) return fail(a,"duplicate label");
        if (a->nlabels>=32 || a->count>=32) return fail(a,"too many labels or instructions");
        label_t *l=&a->labels[a->nlabels++];
        strcpy(l->name,name); l->pc=a->count;
        s=trim(colon+1);
        if (!*s) return true;
    }
    if (*s=='.') {
        if (!strcmp(s,".wrap_target")) {
            if (a->wrap_target>=0||a->count>=32) return fail(a,"invalid or duplicate .wrap_target");
            a->wrap_target=(int)a->count; return true;
        }
        if (!strcmp(s,".wrap")) {
            if (a->wrap>=0||!a->count) return fail(a,"invalid or duplicate .wrap");
            a->wrap=(int)a->count-1; return true;
        }
        if (!strncmp(s,".program",8) && isspace((unsigned char)s[8]) && identifier(trim(s+8))) return true;
        return fail(a,"unsupported directive");
    }
    if (a->count>=PIO_CODE_MAX) return fail(a,"program exceeds 32 instructions");
    instr_t *i=&a->instructions[a->count++];
    strcpy(i->text,s); i->line=a->line;
    return true;
}
static bool target(assembly_t *a,const char *s,uint32_t *n) {
    if (parse_u32(s,n)) return *n<a->count;
    for (unsigned i=0;i<a->nlabels;++i) {
        if (!strcmp(s,a->labels[i].name)) { *n=a->labels[i].pc; return *n<a->count; }
    }
    return false;
}
static bool encode(assembly_t *a,char *s,uint16_t *result) {
    uint32_t delay=0, n=0, pol=0;
    char *d=strchr(s,'[');
    if (d) {
        char *end=strchr(d,']');
        if (!end || *trim(end+1)) return fail(a,"invalid delay suffix");
        *end=0;
        if (!parse_u32(trim(d+1),&delay)||delay>31) return fail(a,"delay must be 0..31");
        *d=0;
    }
    char *t[8]; unsigned nt=0;
    for (char *p=s; *p;) {
        while (*p && (isspace((unsigned char)*p)||*p==',')) ++p;
        if (!*p) break;
        if (nt==8) return fail(a,"too many operands");
        t[nt++]=p;
        while (*p && !isspace((unsigned char)*p)&&*p!=',') ++p;
        if (*p) *p++=0;
    }
    if (!nt) return fail(a,"missing instruction");
    const char *op=t[0]; unsigned w=0;
    const char *const in_src[]={ "pins","x","y","null",NULL,NULL,"isr","osr" };
    const char *const out_dst[]={ "pins","x","y","null","pindirs","pc","isr","exec" };
    const char *const mov_src[]={ "pins","x","y","null",NULL,"status","isr","osr" };
    const char *const mov_dst[]={ "pins","x","y",NULL,"exec","pc","isr","osr" };
    const char *const set_dst[]={ "pins","x","y",NULL,"pindirs" };
    const char *const jmp_cond[]={NULL,"!x","x--","!y","y--","x!=y","pin","!osre"};
    int r,c;
    if (!strcmp(op,"nop") && nt==1) w=0xa042; /* mov y,y */
    else if (!strcmp(op,"jmp") && (nt==2||nt==3)) {
        const int condition=nt==2?0:index_of(t[1],jmp_cond,8);
        if (condition<0||!target(a,t[nt-1],&n)) return fail(a,"invalid jump condition or target");
        w=((unsigned)condition<<5)|n;
    } else if ((!strcmp(op,"in")||!strcmp(op,"out")) && nt==3) {
        bool is_out=!strcmp(op,"out");
        r=index_of(t[1],is_out?out_dst:in_src,8);
        if (r<0||!parse_u32(t[2],&n)||n<1||n>32) return fail(a,"invalid shift operand/count (1..32)");
        w=(is_out?0x6000u:0x4000u)|((unsigned)r<<5)|(n&31u);
    } else if (!strcmp(op,"mov") && nt==3) {
        r=index_of(t[1],mov_dst,8);
        char *src=t[2]; unsigned transform=0;
        if (*src=='~'||*src=='!') { transform=1; ++src; }
        else if (src[0]==':' && src[1]==':') { transform=2; src+=2; }
        c=index_of(src,mov_src,8);
        if (r<0||c<0) return fail(a,"invalid mov destination/source");
        w=0xa000u|((unsigned)r<<5)|(transform<<3)|(unsigned)c;
    } else if (!strcmp(op,"set") && nt==3) {
        r=index_of(t[1],set_dst,5);
        if (r<0||!parse_u32(t[2],&n)||n>31) return fail(a,"invalid set destination/value (0..31)");
        w=0xe000u|((unsigned)r<<5)|n;
    } else if (!strcmp(op,"push")||!strcmp(op,"pull")) {
        bool pull=!strcmp(op,"pull"), cond=false, mode=false, block=true;
        for (unsigned i=1;i<nt;++i) {
            if (!cond&&!strcmp(t[i],pull?"ifempty":"iffull")) cond=true;
            else if (!mode&&(!strcmp(t[i],"block")||!strcmp(t[i],"noblock"))) { block=!strcmp(t[i],"block");mode=true; }
            else return fail(a,"invalid or duplicate push/pull option");
        }
        w=0x8000u|(pull?0x80u:0)|(cond?0x40u:0)|(block?0x20u:0);
    } else if (!strcmp(op,"wait") && (nt==4||nt==5)) {
        const char *const sources[]={"gpio","pin","irq"};
        r=index_of(t[2],sources,3);
        if (r<0||!parse_u32(t[1],&pol)||pol>1||!parse_u32(t[3],&n)||n>(r==2?7u:31u)) return fail(a,"invalid wait operands");
        if (nt==5) {
            if (r!=2||strcmp(t[4],"rel")) return fail(a,"relative wait requires irq");
            n|=16;
        }
        w=0x2000u|(pol<<7)|((unsigned)r<<5)|n;
    } else if (!strcmp(op,"irq") && nt>=2 && nt<=4) {
        unsigned i=1, mode=0;
        if (!strcmp(t[i],"set")) ++i;
        else if (!strcmp(t[i],"wait")) {mode=0x20;++i;}
        else if (!strcmp(t[i],"clear")) {mode=0x40;++i;}
        if (i>=nt||!parse_u32(t[i++],&n)||n>7) return fail(a,"invalid irq index");
        if (i<nt && !strcmp(t[i],"rel")) {n|=16;++i;}
        if (i!=nt) return fail(a,"invalid irq option");
        w=0xc000u|mode|n;
    } else return fail(a,"unknown instruction or invalid operand count");
    *result=(uint16_t)(w|(delay<<8));
    return true;
}
bool pio_assemble(const char *source,pio_image_t *out,asm_error_t *error) {
    static assembly_t a;
    memset(&a,0,sizeof a);
    a.wrap_target=-1; a.wrap=-1; a.error=error;
    pio_image_t image={0};
    if (error) *error=(asm_error_t){0};
    if (!source||!out) return fail(&a,"null source/output");
    if (strlen(source)>=ASM_SOURCE_MAX) return fail(&a,"source too long");
    while (*source) {
        char line[ASM_LINE_MAX];
        const char *end=strchr(source,'\n');
        size_t len=end?(size_t)(end-source):strlen(source);
        ++a.line;
        if (len>=sizeof line) return fail(&a,"line too long");
        memcpy(line,source,len); line[len]=0;
        if (!scan(&a,line)) return false;
        source+=len+(end!=NULL);
    }
    if (!a.count) return fail(&a,"empty program");
    if (a.wrap_target<0) a.wrap_target=0;
    if (a.wrap<0) a.wrap=(int)a.count-1;
    if (a.wrap_target>a.wrap || a.wrap>=(int)a.count) return fail(&a,"invalid wrap range");
    for (unsigned i=0;i<a.count;++i) {
        a.line=a.instructions[i].line;
        if (!encode(&a,a.instructions[i].text,&image.code[i])) return false;
    }
    image.length=(uint8_t)a.count;
    image.wrap_target=(uint8_t)a.wrap_target;
    image.wrap=(uint8_t)a.wrap;
    *out=image;
    return true;
}
