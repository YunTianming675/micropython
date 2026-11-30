#include <inttypes.h>
#include "console.h"
#include "utils/log.h"

#ifndef __IPC_DEBUG
#define __IPC_DEBUG		1
#endif

#if __IPC_DEBUG
#define IPC_LOGD(msg, ...)			LOG_D(__FUNCTION__, msg, ##__VA_ARGS__)
#define IPC_LOGI(msg, ...)			LOG_I(__FUNCTION__, msg, ##__VA_ARGS__)
#define IPC_LOGW(msg, ...)			LOG_W(__FUNCTION__, msg, ##__VA_ARGS__)
#define IPC_LOGE(msg, ...)			LOG_E(__FUNCTION__, msg, ##__VA_ARGS__)
#else
#define IPC_LOGD(msg, ...)
#define IPC_LOGI(msg, ...)
#define IPC_LOGW(msg, ...)
#define IPC_LOGE(msg, ...)
#endif

void IPC_Callback(ipc_callback_args_t *p_args)
{
	switch (p_args->event) {
	case IPC_EVENT_IRQ0:
		CONSOLE_IPCIrqHandle();
		break;
	case IPC_EVENT_IRQ1:
		break;
	case IPC_EVENT_IRQ2:
		break;
	case IPC_EVENT_IRQ3:
		break;
	case IPC_EVENT_IRQ4:
		break;
	case IPC_EVENT_IRQ5:
		break;
	case IPC_EVENT_IRQ6:
		break;
	case IPC_EVENT_IRQ7:
		break;
	case IPC_EVENT_MESSAGE_RECEIVED:
		CONSOLE_IPCMsgHandle(p_args->message);
		break;
	case IPC_EVENT_FIFO_ERROR_EMPTY:
		IPC_LOGE("FIFO Empty");
		break;
	case IPC_EVENT_FIFO_ERROR_FULL:
		IPC_LOGE("FIFO Full");
		break;
	default:
		IPC_LOGW("Uncheck event: 0x%X", p_args->event);
		break;
	}
}
