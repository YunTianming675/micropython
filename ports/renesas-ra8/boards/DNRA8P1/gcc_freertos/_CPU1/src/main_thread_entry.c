#include <stdio.h>

#include "console.h"
#include "main_thread.h"

#include "SEGGER_RTT/SEGGER_RTT.h"
#include "utils/log.h"

#ifndef __MAIN_THREAD_DUBUG
#define __MAIN_THREAD_DUBUG		1
#endif

#if __MAIN_THREAD_DUBUG
#define LOGD(msg, ...)			LOG_D(__FUNCTION__, msg, ##__VA_ARGS__)
#define LOGI(msg, ...)			LOG_I(__FUNCTION__, msg, ##__VA_ARGS__)
#define LOGW(msg, ...)			LOG_W(__FUNCTION__, msg, ##__VA_ARGS__)
#define LOGE(msg, ...)			LOG_E(__FUNCTION__, msg, ##__VA_ARGS__)
#else
#define LOGD(msg, ...)
#define LOGI(msg, ...)
#define LOGW(msg, ...)
#define LOGE(msg, ...)
#endif

static void waitConsoleConnect(void);

void main_thread_entry(void *pvParameters)
{
	FSP_PARAMETER_NOT_USED(pvParameters);

	R_IPC_Open(g_ipc0.p_ctrl, g_ipc0.p_cfg);
	R_IPC_Open(g_ipc1.p_ctrl, g_ipc1.p_cfg);
	CONSOLE_Init();
	waitConsoleConnect();

	puts("\x1b[2J\x1b[H");
    puts("\x1B[0m");
	printf("FSP Version: %s\r\n", FSP_VERSION_STRING);

	while (1) {
		CONSOLE_Task(5);
		vTaskDelay(1);
	}
}

#if LOG_CFG_EN_TIMESTAMP
void LOG_GetTime(uint32_t *s, uint32_t *ms)
{
	TickType_t tick;

	if (__get_IPSR() == 0) {
		tick = xTaskGetTickCount();
	}
	else {
		tick = xTaskGetTickCountFromISR();
	}

	*s = tick / 1000;
	*ms = tick % 1000;
}
#endif

static void waitConsoleConnect(void)
{
	uint32_t cnt = 0;

	while (CONSOLE_IsConnect() == false) {
		vTaskDelay(1);
		cnt++;
		if (cnt >= 2000) {
			cnt = 0;
			LOGE("Console still doesn't connect");
		}
	}

	LOGD("Console connect");
}
