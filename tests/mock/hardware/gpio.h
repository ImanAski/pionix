#ifndef MOCK_GPIO_H
#define MOCK_GPIO_H
#include <stdbool.h>
#define GPIO_IN false
void gpio_init(unsigned);
void gpio_set_dir(unsigned,bool);
#endif
