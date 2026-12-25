#ifndef PIONIX_KERNELS_H
#define PIONIX_KERNELS_H
#include <stddef.h>
typedef struct { const char *name, *description, *source; } kernel_t;
extern const kernel_t kernels[];
extern const size_t kernel_count;
const kernel_t *kernel_find(const char *name);
#endif
