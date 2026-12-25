#ifndef MOCK_WATCHDOG_H
#define MOCK_WATCHDOG_H
#include <stdint.h>
#include <stdbool.h>
bool watchdog_enable_caused_reboot(void);
void watchdog_enable(uint32_t,bool);
void watchdog_update(void);
void watchdog_disable(void);
#endif
