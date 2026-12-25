#include "lab.h"
#include "lab_hw.h"
#include "lab_hw_mock.h"
#include "compute.h"
#include "mock.h"
#include <assert.h>
#include <stdio.h>

int main(void){
    mock_reset();compute_init();lab_hw_mock_reset();lab_init();
    assert(lab_stock_khz()==125000);
    assert(lab_clock_set(200000)==LAB_LOCKED);
    assert(lab_clock_set(301000)==LAB_BAD_ARG);
    lab_unlock();assert(lab_clock_set(137000)==LAB_PLL);
    assert(lab_clock_set(200000)==LAB_LOCKED);
    lab_unlock();assert(lab_clock_set(200000)==LAB_OK);
    assert(lab_hw_mock_armed()&&lab_hw_clock_khz()==200000);
    lab_hw_mock_reboot();lab_init();
    uint32_t khz,stage,seed;
    assert(lab_recovery(&khz,&stage,&seed)&&khz==200000&&stage==2);
    assert(lab_hw_clock_khz()==125000&&!lab_hw_mock_armed());
    lab_unlock();lab_hw_mock_temp(70000);assert(lab_clock_set(200000)==LAB_THERMAL);
    lab_hw_mock_temp(32000);
    lab_result_t r;
    unsigned n;const char *const *names=lab_tests(&n);
    for(unsigned i=0;i<n;++i){
        assert(lab_bench(names[i],3,123,8,&r)==LAB_OK);
        assert(r.completed==3&&r.errors==0&&r.words>0);
        assert(mock_dma_claimed()==0&&!mock_memory_mask(0)&&!mock_memory_mask(1));
    }
    lab_hw_mock_corrupt(true);
    assert(lab_bench("dma.copy",2,123,1,&r)==LAB_MISMATCH&&r.errors==1);
    lab_hw_mock_corrupt(false);lab_hw_mock_fail_copy(true);
    assert(lab_bench("dma.copy",1,2,1,&r)==LAB_IO);
    lab_hw_mock_fail_copy(false);
    lab_unlock();assert(lab_clock_set(200000)==LAB_OK);
    lab_hw_mock_corrupt(true);
    assert(lab_bench("dma.copy",1,1,1,&r)==LAB_MISMATCH);
    assert(lab_hw_clock_khz()==125000&&!lab_hw_mock_armed());
    lab_hw_mock_corrupt(false);
    lab_unlock();assert(lab_clock_set(200000)==LAB_OK);lab_hw_mock_temp(70000);
    assert(lab_bench("cpu.integer",1,1,1,&r)==LAB_THERMAL);
    assert(lab_hw_clock_khz()==125000);
    lab_hw_mock_temp(32000);
    lab_unlock();mock_add_time(31000000);assert(lab_clock_set(200000)==LAB_LOCKED);
    lab_unlock();assert(lab_clock_set(200000)==LAB_OK);mock_add_time(31000000);lab_poll();
    assert(lab_hw_clock_khz()==125000&&!lab_hw_mock_armed());
    lab_unlock();assert(lab_clock_set(200000)==LAB_OK);
    lab_hw_mock_temp(70000);mock_add_time(1000001);lab_poll();
    assert(lab_hw_clock_khz()==125000&&!lab_hw_mock_armed());
    assert(lab_bench("no-such",1,1,1,&r)==LAB_BAD_ARG);
    puts("PASS lab: opt-in, clock rejection, watchdog metadata, thermal stop, all nine tests, DMA fault injection, cleanup");
}
