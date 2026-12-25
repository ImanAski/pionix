#include "kernels.h"
#include <string.h>
const kernel_t kernels[]={
    {"echo","32-bit FIFO loopback",
        ".wrap_target\npull block\nmov isr, osr\npush block\n.wrap\n"},
    {"invert","32-bit bitwise NOT",
        ".wrap_target\npull block\nmov isr, ~osr\npush block\n.wrap\n"},
    {"reverse","32-bit bit reversal",
        ".wrap_target\npull block\nmov isr, ::osr\npush block\n.wrap\n"},
    {"popcount","Count set bits in a 32-bit word",
        ".wrap_target\npull block\nmov isr, ~null\nset y, 31\n"
        "bit: out x, 1\njmp !x zero\nmov x, isr\njmp x-- save\n"
        "save: mov isr, x\nzero: jmp y-- bit\nmov isr, ~isr\npush block\n.wrap\n"},
    {"add8","Add two packed unsigned bytes (A in bits 7:0, B in 15:8)",
        ".wrap_target\npull block\nout x, 8\nout y, 8\nmov x, ~x\n"
        "loop: jmp y-- inc\nmov isr, ~x\npush block\njmp done\n"
        "inc: jmp x-- loop\ndone: nop\n.wrap\n"},
    {"span","Hold four GPIO color bits for count+1 loop cycles (not a video driver)",
        ".wrap_target\npull block\nout x, 16\nout pins, 4\n"
        "hold: jmp x-- hold\n.wrap\n"},
};
const size_t kernel_count=sizeof kernels/sizeof kernels[0];
const kernel_t *kernel_find(const char *name) {
    for(size_t i=0;i<kernel_count;++i) if(!strcmp(name,kernels[i].name)) return &kernels[i];
    return NULL;
}
