#include "common.h"
#include "console.h"
#include "hal_data.h"

TaskHandle_t g_console_thread_handle;

void CONSOLE_Thread(void *param)
{
	(void)param;

	while (1) {
		CONSOLE_Task(5);
		vTaskDelay(1);
	}
}
