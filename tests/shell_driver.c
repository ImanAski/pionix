#include "compute.h"
#include "shell.h"
#include "lab.h"
#include "lab_hw_mock.h"
#include "mock.h"
#include <stdio.h>
int main(void){
    mock_reset();compute_init();lab_hw_mock_reset();lab_init();shell_init();
    while(!feof(stdin)){compute_poll();lab_poll();shell_poll();}
    compute_reset();return 0;
}
