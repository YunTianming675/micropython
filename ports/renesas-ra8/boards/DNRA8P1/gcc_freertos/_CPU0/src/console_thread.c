#include "board_common.h"
#include "console.h"
#include "hal_data.h"
#include "mphalport.h"

TaskHandle_t g_console_thread_handle;

void CONSOLE_Thread(void *param)
{
	(void)param;

	while (1) {
		CONSOLE_Task();
		mp_hal_stdin_process();
		vTaskDelay(1);
	}
}
