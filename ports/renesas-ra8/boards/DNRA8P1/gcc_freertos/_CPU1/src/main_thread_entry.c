#include <stdio.h>

#include "console.h"
#include "main_thread.h"

#include "perf_counter/perf_counter.h"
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

static bool s_perfc_ready = false;

static void waitConsoleConnect(void);

void main_thread_entry(void *pvParameters)
{
	FSP_PARAMETER_NOT_USED(pvParameters);

	perfc_init(true);
	s_perfc_ready = true;
	R_IPC_Open(g_ipc0.p_ctrl, g_ipc0.p_cfg);
	R_IPC_Open(g_ipc1.p_ctrl, g_ipc1.p_cfg);
	CONSOLE_Init();
	waitConsoleConnect();

	puts("\x1b[2J\x1b[H");
    puts("\x1B[0m");
	printf("FSP Version: %s\r\n", FSP_VERSION_STRING);

	while (1) {
		CONSOLE_Task();
		vTaskDelay(1);
	}
}

void vApplicationTickHook(void)
{
	if (s_perfc_ready) {
		perfc_port_insert_to_system_timer_insert_ovf_handler();
	}
}

#if LOG_CFG_EN_TIMESTAMP
void LOG_GetTime(uint32_t *s, uint32_t *ms)
{
	int64_t t = get_system_ms();
	*s = (uint32_t)(t / 1000);
	*ms = (uint32_t)(t % 1000);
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
