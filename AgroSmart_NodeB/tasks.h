#ifndef TASKS_H
#define TASKS_H

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Forward declarations
void vHealthTask(void *pvParameters);
void vSdTask(void *pvParameters);
void vLoraTask(void *pvParameters);
void vUartTask(void *pvParameters);
void vDecisionTask(void *pvParameters);
void vEnvironmentTask(void *pvParameters);
void vCloudTask(void *pvParameters);
void vLedTask(void *pvParameters);

// True while Node B holds a fresh enough Node C heartbeat token to send an irrigation command.
bool loraCommandPathReady();

// True once the LoRa transceiver has answered and been configured (false while it is still being retried).
bool loraRadioOnline();

// Handle an operator command byte (PILINK_CMD_*) exactly as if it came from the Pi Pico display.
void piLinkInjectCommand(uint8_t cmd);

#endif
