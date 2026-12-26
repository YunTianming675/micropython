#include <inttypes.h>
#include <stdio.h>

#include "board_common.h"
#include "console.h"
#include "mpconfigport.h"
#include "repl_thread.h"

#include "perf_counter/perf_counter.h"
#include "SEGGER_RTT/SEGGER_RTT.h"
#include "utils/log.h"

#include "py/builtin.h"
#include "py/cstack.h"
#include "py/gc.h"
#include "py/mphal.h"
#include "py/mpprint.h"
#include "py/runtime.h"
#include "shared/runtime/pyexec.h"

#ifndef __REPL_THREAD_DUBUG
#define __REPL_THREAD_DUBUG		1
#endif

#if __REPL_THREAD_DUBUG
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

static uint8_t s_cpu1_up_buffer[SEGGER_UP_BUFFER_1_SIZE] __attribute__((section(".rtt_share")));

#if MICROPY_ENABLE_GC
static char s_mp_heap[MICROPY_HEAP_SIZE];
#endif

static void waitConsoleConnect(void);

void repl_thread_entry(void *pvParameters)
{
	int result;

	FSP_PARAMETER_NOT_USED(pvParameters);

	perfc_init(false);

	memset(s_cpu1_up_buffer, 0, SEGGER_UP_BUFFER_1_SIZE);
	SEGGER_RTT_Init();
	SEGGER_RTT_ConfigUpBuffer(1, "CPU1", s_cpu1_up_buffer, SEGGER_UP_BUFFER_1_SIZE, SEGGER_RTT_MODE_NO_BLOCK_SKIP);

	R_IPC_Open(g_ipc0.p_ctrl, g_ipc0.p_cfg);
	R_IPC_Open(g_ipc1.p_ctrl, g_ipc1.p_cfg);
	R_BSP_SecondaryCoreStart();
	CONSOLE_Init();
	waitConsoleConnect();
	xTaskCreate(CONSOLE_Thread,
				"CONSOLE_Thread",
				CONSOLE_THREAD_STACK_SIZE,
				NULL,
				CONSOLE_THREAD_PRIORITY,
				&g_console_thread_handle);
	
	R_RSIP_Open(g_rsip.p_ctrl, g_rsip.p_cfg);

soft_reset:
	/* Must less than thread stack size, current: 0x2000 */
	mp_cstack_init_with_sp_here(0x1C00);
#if MICROPY_ENABLE_GC
	gc_init(s_mp_heap, s_mp_heap + sizeof(s_mp_heap));
#endif
	mp_init();

	while (1) {
		if (pyexec_mode_kind == PYEXEC_MODE_RAW_REPL) {
			result = pyexec_raw_repl();
			switch (result) {
			case 0:
				LOGD("Raw REPL normal exit");
				break;
			case PYEXEC_FORCED_EXIT:
				LOGW("Raw REPL forced exit");
				break;
			default:
				LOGW("Raw REPL exit unknow: 0x%" PRIX32, result);
				break;
			}
		}
		else {
			result = pyexec_friendly_repl();
			switch (result) {
			case 0:
				LOGD("Friendly REPL normal exit");
				break;
			case PYEXEC_FORCED_EXIT:
				LOGW("Friendly REPL forced exit");
				break;
			default:
				LOGW("Friendly REPL exit unknow: 0x%" PRIX32, result);
				break;
			}
		}

		if (result != 0) {
			break;
		}
	}

	/* tests script need this string to handshake */
	mp_hal_stdout_tx_str("MPY: soft reboot\r\n");
	mp_deinit();
	goto soft_reset;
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
