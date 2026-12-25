#ifndef PIONIX_ASSEMBLER_H
#define PIONIX_ASSEMBLER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define PIO_CODE_MAX 32
#define ASM_SOURCE_MAX 4096
#define ASM_LINE_MAX 128
typedef struct {
    uint16_t code[PIO_CODE_MAX];
    uint8_t length, wrap_target, wrap;
} pio_image_t;
typedef struct { unsigned line; char message[96]; } asm_error_t;
/* On failure the output image is unchanged. No dynamic allocation. Non-reentrant. */
bool pio_assemble(const char *source, pio_image_t *out, asm_error_t *error);
bool parse_u32(const char *s, uint32_t *value);
#endif
