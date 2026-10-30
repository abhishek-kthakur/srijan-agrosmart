#pragma once
#ifndef LED_TASK_H
#define LED_TASK_H

// ─────────────────────────────────────────────────────────────────────────────
// led_task.h - AgroSmart Node B status LEDs (PCA9685 + five single-colour LEDs)
//
// Hardware : PCA9685 16-channel PWM driver on I2C-1 (Wire1), address 0x40, 1 kHz, 12-bit.
//            Channels 0-4, one LED each; colours and meaning: led_logic.h.
//
// What each LED shows and how it is decided: led_logic.h (pure logic, tested on a PC).
// ─────────────────────────────────────────────────────────────────────────────

// FreeRTOS task update period; must equal LED_TICK_MS in led_logic.h (patterns are in ticks).
#define LED_UPDATE_PERIOD_MS 50
#define LED_HEALTH_POLL_MS   500  // re-read SystemHealthState every 500 ms

void vLedTask(void *pvParameters);

#endif  // LED_TASK_H
