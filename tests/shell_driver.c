#include "compute.h"
#include "shell.h"
#include "mock.h"
#include <stdio.h>
int main(void){
    mock_reset();compute_init();shell_init();
    while(!feof(stdin)){compute_poll();shell_poll();}
    compute_reset();return 0;
}
