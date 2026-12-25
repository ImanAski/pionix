#ifndef LAB_HW_MOCK_H
#define LAB_HW_MOCK_H
#include <stdbool.h>
#include <stdint.h>
void lab_hw_mock_reset(void);
void lab_hw_mock_temp(int32_t t);
void lab_hw_mock_corrupt(bool b);
void lab_hw_mock_fail_copy(bool b);
void lab_hw_mock_reboot(void);
bool lab_hw_mock_armed(void);
#endif
