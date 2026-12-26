#ifndef __BOARD_COMMON_H
#define __BOARD_COMMON_H

#ifdef __cplusplus
extern "C" {
#endif

#define SEGGER_UP_BUFFER_1_SIZE		8192

#if _RA_CORE == CPU0

#include "FreeRTOS.h"
#include "task.h"

#define CONSOLE_THREAD_STACK_SIZE	0x100
#define CONSOLE_THREAD_PRIORITY		10

extern TaskHandle_t g_console_thread_handle;

void CONSOLE_Thread(void *param);

#endif /* #if _RA_CORE  == CPU0 */

#if _RA_CORE == CPU1
#endif /* #if _RA_CORE == CPU1 */

#ifdef __cplusplus
}
#endif

#endif /* #ifndef __COMMON_H */
