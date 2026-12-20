#include "xt30.h"
#include "FreeRTOS.h"
#include "task.h"

/* INA226 retains its old result on failure. Publish a coherent pair only
 * after a successful read, and expire it if the 50 ms task stops. */
static xt30_sample_t sample;
static uint32_t sampled;
void xt30_publish(int32_t uv,int32_t ua){
    bool valid=uv>=5000000 && uv<=36000000 && ua>=-20500000 && ua<=20500000;
    int32_t ma=ua/1000;
    if(ma>-10 && ma<10)ma=0;
    xt30_sample_t next={valid?ma:0,valid?uv/1000:0,valid};
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    sample=next;
    sampled=xTaskGetTickCount();
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
}

xt30_sample_t xt30_sample(void){
#ifndef SOLIS_SIM
    taskENTER_CRITICAL();
#endif
    xt30_sample_t value=sample;
    uint32_t age=xTaskGetTickCount()-sampled;
#ifndef SOLIS_SIM
    taskEXIT_CRITICAL();
#endif
    return age>pdMS_TO_TICKS(500)?(xt30_sample_t){0}:value;
}
