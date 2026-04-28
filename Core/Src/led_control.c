#include "led_control.h"

void LED_Blink_Custom(uint32_t on_time_ms, uint32_t off_time_ms)
{
    /* 點亮 LED (輸出 0) */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, GPIO_PIN_RESET);
    HAL_Delay(on_time_ms);

    /* 關閉 LED (輸出 1) */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, GPIO_PIN_SET);
    HAL_Delay(off_time_ms);
}
