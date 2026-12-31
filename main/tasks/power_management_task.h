#ifndef POWER_MANAGEMENT_TASK_H_
#define POWER_MANAGEMENT_TASK_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct GlobalState GlobalState;

typedef struct
{
    float fan_perc;
    uint16_t fan_rpm;
    uint16_t fan2_rpm;
    float chip_temp_avg;
    float chip_temp2_avg;
    float vr_temp;
    float voltage;
    float frequency_value;
    float actual_frequency;    
    float expected_hashrate;
    float power;
    float current;
    float core_voltage;
    float ac_input_v;          /* Costean 40T: YeeGo PSU AC input volts (0 = unknown) */
    bool power_estimated;      /* Costean 40T: power is an estimate, IOUT could not be read */
} PowerManagementModule;

void POWER_MANAGEMENT_init_frequency(GlobalState * GLOBAL_STATE);

void POWER_MANAGEMENT_task(void * pvParameters);

#endif
