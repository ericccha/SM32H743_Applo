#ifndef LED_CONTROL_H
#define LED_CONTROL_H
#include <stdint.h>
#include "main.h"

/* 
 * 控制 LED 閃爍的函數。
 * @param on_time_ms  : 亮起的時間 (毫秒)
 * @param off_time_ms : 熄滅的時間 (毫秒)
 */
void LED_Blink_Custom(uint32_t on_time_ms, uint32_t off_time_ms);

#endif /* LED_CONTROL_H */
