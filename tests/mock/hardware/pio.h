#ifndef MOCK_PIO_H
#define MOCK_PIO_H
#include <stdbool.h>
#include <stdint.h>
typedef unsigned int uint;
typedef struct { volatile uint32_t txf[4],rxf[4]; } pio_hw_t;
typedef pio_hw_t *PIO;
extern PIO pio0,pio1;
typedef struct pio_program { const uint16_t *instructions; uint8_t length; int8_t origin; uint8_t pio_version; } pio_program_t;
typedef struct { unsigned wrap_target,wrap; bool right,ap,au; unsigned pt,st; float div; } pio_sm_config;
enum pio_src_dest {pio_pins=0,pio_x=1,pio_y=2,pio_null=3,pio_isr=6,pio_osr=7};
static inline uint pio_encode_set(enum pio_src_dest d,uint n){return 0xe000u|((unsigned)d<<5)|n;}
static inline uint pio_encode_mov(enum pio_src_dest d,enum pio_src_dest s){return 0xa000u|((unsigned)d<<5)|(unsigned)s;}
void pio_sm_claim(PIO,uint);
bool pio_can_add_program(PIO,const pio_program_t *);
int pio_add_program(PIO,const pio_program_t *);
void pio_remove_program(PIO,const pio_program_t *,uint);
pio_sm_config pio_get_default_sm_config(void);
void sm_config_set_wrap(pio_sm_config *,uint,uint);
void sm_config_set_clkdiv(pio_sm_config *,float);
void sm_config_set_out_shift(pio_sm_config *,bool,bool,uint);
void sm_config_set_in_shift(pio_sm_config *,bool,bool,uint);
void sm_config_set_out_pins(pio_sm_config *,uint,uint);
void sm_config_set_set_pins(pio_sm_config *,uint,uint);
void sm_config_set_in_pins(pio_sm_config *,uint);
void sm_config_set_jmp_pin(pio_sm_config *,uint);
void pio_sm_init(PIO,uint,uint,const pio_sm_config *);
void pio_sm_exec(PIO,uint,uint);
void pio_sm_set_enabled(PIO,uint,bool);
void pio_sm_clear_fifos(PIO,uint);
void pio_gpio_init(PIO,uint);
void pio_sm_set_pins_with_mask(PIO,uint,uint32_t,uint32_t);
void pio_sm_set_consecutive_pindirs(PIO,uint,uint,uint,bool);
bool pio_sm_is_tx_fifo_full(PIO,uint);
bool pio_sm_is_rx_fifo_empty(PIO,uint);
void pio_sm_put(PIO,uint,uint32_t);
uint32_t pio_sm_get(PIO,uint);
uint pio_get_dreq(PIO,uint,bool);
void pio_interrupt_clear(PIO,uint);
#endif
