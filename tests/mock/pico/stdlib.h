#ifndef MOCK_STDLIB_H
#define MOCK_STDLIB_H
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
bool stdio_init_all(void);
int getchar_timeout_us(uint32_t);
uint64_t time_us_64(void);
void tight_loop_contents(void);
#endif
