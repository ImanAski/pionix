#include "lab_hw.h"
#include "mock.h"
#include <string.h>
static uint32_t clock=125000,scratch[4];
static int32_t temp=32000;
static bool reset_flag,corrupt,fail_copy,armed;
void lab_hw_mock_reset(void){clock=125000;temp=32000;memset(scratch,0,sizeof scratch);reset_flag=corrupt=fail_copy=armed=false;}
void lab_hw_mock_temp(int32_t t){temp=t;}
void lab_hw_mock_corrupt(bool b){corrupt=b;}
void lab_hw_mock_fail_copy(bool b){fail_copy=b;}
void lab_hw_mock_reboot(void){clock=125000;reset_flag=true;armed=false;}
bool lab_hw_mock_armed(void){return armed;}
void lab_hw_init(void){}
uint32_t lab_hw_clock_khz(void){return clock;}
uint32_t lab_hw_measure_khz(void){mock_advance(2);return clock;}
bool lab_hw_clock_possible(uint32_t khz){return khz%1000==0&&khz!=137000;}
bool lab_hw_set_khz(uint32_t khz){if(!lab_hw_clock_possible(khz))return false;clock=khz;return true;}
int32_t lab_hw_temp_mc(void){mock_advance(1);return temp;}
bool lab_hw_watchdog_reset(void){return reset_flag;}
uint32_t lab_hw_scratch_read(unsigned i){return scratch[i];}
void lab_hw_scratch_write(unsigned i,uint32_t v){scratch[i]=v;}
void lab_hw_watchdog_arm(void){armed=true;}
void lab_hw_watchdog_feed(void){}
void lab_hw_watchdog_disable(void){armed=false;}
bool lab_hw_dma_copy(const uint32_t *src,uint32_t *dst,unsigned words,uint32_t ms){
    (void)ms;if(fail_copy)return false;
    memcpy(dst,src,words*sizeof *src);if(corrupt&&words)dst[0]^=1u;
    mock_advance(5);return true;
}
