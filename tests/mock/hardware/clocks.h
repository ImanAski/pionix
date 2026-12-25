#ifndef MOCK_CLOCKS_H
#define MOCK_CLOCKS_H
#include <stdint.h>
#include <stdbool.h>
typedef unsigned int uint;
#define CLOCKS_FC0_SRC_VALUE_CLK_SYS 9u
enum {clk_sys};
uint32_t clock_get_hz(unsigned);
uint32_t frequency_count_khz(uint);
bool check_sys_clock_khz(uint32_t,uint *,uint *,uint *);
bool set_sys_clock_khz(uint32_t,bool);
#endif
