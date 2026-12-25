#include "lab_hw.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/adc.h"
#include "hardware/dma.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include <limits.h>

void lab_hw_init(void) {
    adc_init();
    adc_set_temp_sensor_enabled(true);
    adc_select_input(4);
}
uint32_t lab_hw_clock_khz(void){return clock_get_hz(clk_sys)/1000u;}
uint32_t lab_hw_measure_khz(void){return frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS);}
bool lab_hw_clock_possible(uint32_t khz){
    uint vco,post1,post2;
    return check_sys_clock_khz(khz,&vco,&post1,&post2);
}
/* SDK configures PLL_SYS; no VREG changes. USB PLL is left alone. */
bool lab_hw_set_khz(uint32_t khz){return set_sys_clock_khz(khz,false);}
int32_t lab_hw_temp_mc(void){
    adc_select_input(4);
    uint32_t sum=0;
    (void)adc_read();
    for(unsigned i=0;i<16;++i)sum+=adc_read();
    /* Typical datasheet transfer curve, assuming nominal 3.3V ADC reference.
       Not calibrated, not an absolute die-temperature guarantee. */
    float volts=(float)sum*(3.3f/(4096.0f*16.0f));
    float c=27.0f-(volts-0.706f)/0.001721f;
    if(c < -40.0f || c > 150.0f) return INT32_MIN;
    return (int32_t)(c*1000.0f);
}
bool lab_hw_watchdog_reset(void){return watchdog_enable_caused_reboot();}
uint32_t lab_hw_scratch_read(unsigned i){return watchdog_hw->scratch[i];}
void lab_hw_scratch_write(unsigned i,uint32_t v){watchdog_hw->scratch[i]=v;}
void lab_hw_watchdog_arm(void){watchdog_enable(6000,false);}
void lab_hw_watchdog_feed(void){watchdog_update();}
void lab_hw_watchdog_disable(void){watchdog_disable();}
bool lab_hw_dma_copy(const uint32_t *src,uint32_t *dst,unsigned words,uint32_t timeout_ms){
    int ch=dma_claim_unused_channel(false);
    if(ch<0)return false;
    dma_channel_config c=dma_channel_get_default_config((unsigned)ch);
    channel_config_set_transfer_data_size(&c,DMA_SIZE_32);
    channel_config_set_read_increment(&c,true);
    channel_config_set_write_increment(&c,true);
    channel_config_set_dreq(&c,DREQ_FORCE);
    uint64_t start=time_us_64();
    dma_channel_configure((unsigned)ch,&c,dst,src,words,true);
    while(dma_channel_is_busy((unsigned)ch)){
        if(time_us_64()-start>=1000ull*timeout_ms){
            dma_channel_abort((unsigned)ch);
            dma_channel_unclaim((unsigned)ch);
            return false;
        }
        tight_loop_contents();
    }
    dma_channel_unclaim((unsigned)ch);
    return true;
}
