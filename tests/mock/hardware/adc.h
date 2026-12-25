#ifndef MOCK_ADC_H
#define MOCK_ADC_H
#include <stdint.h>
#include <stdbool.h>
void adc_init(void);
void adc_set_temp_sensor_enabled(bool);
void adc_select_input(unsigned);
uint16_t adc_read(void);
#endif
