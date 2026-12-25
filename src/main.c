#include "pico/stdlib.h"
#include "compute.h"
#include "shell.h"
#include "lab.h"

int main(void) {
    stdio_init_all();
    compute_init();
    lab_init();
    /* USB enumeration is asynchronous. Press Enter to obtain a prompt. */
    shell_init();
    for (;;) {
        compute_poll();
        lab_poll();
        shell_poll();
        tight_loop_contents();
    }
}
