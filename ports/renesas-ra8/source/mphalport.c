#include <stdio.h>

#include "console.h"
#include "hal_data.h"
#include "mphalport.h"
#include "FreeRTOS.h"
#include "task.h"

#include "perf_counter/perf_counter.h"

#include "py/builtin.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/mpconfig.h"
#include "py/mperrno.h"
#include "py/runtime.h"
#include "py/stream.h"
#include "shared/runtime/gchelper.h"

#if BOARD == DNRA8P1
#include "utils/log.h"
#define MPHALPORT_HAS_LOG		1
#else
#define MPHALPORT_HAS_LOG		0
#endif

#if MPHALPORT_HAS_LOG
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

int g_mp_interrupt_char = -1;
static double s_per_ns = 1.0; /* The number of nanoseconds in each clock cycle */

void mp_hal_delay_ms(mp_uint_t ms)
{
    if (__get_IPSR() == 0) {
        vTaskDelay(ms);
    }
    else {
        R_BSP_SoftwareDelay(ms, BSP_DELAY_UNITS_MILLISECONDS);
    }
}

void mp_hal_delay_us(mp_uint_t us)
{
    R_BSP_SoftwareDelay(us, BSP_DELAY_UNITS_MICROSECONDS);
}

void mp_hal_set_interrupt_char(char c)
{
	g_mp_interrupt_char = c;
}

int mp_hal_stdin_rx_chr(void)
{
    unsigned char c;

    while (CONSOLE_HasData() == 0) {
        taskYIELD();
    }
    CONSOLE_Read(&c, 1);

    return c;
}

uintptr_t mp_hal_stdio_poll(uintptr_t poll_flags)
{
    uintptr_t ret = 0;

    if ((poll_flags & MP_STREAM_POLL_RD) && CONSOLE_HasData()) {
        ret |= MP_STREAM_POLL_RD;
    }

    if (poll_flags & MP_STREAM_POLL_WR) {
        ret |= MP_STREAM_POLL_WR;
    }

    return ret;
}

void mp_hal_stdout_tx_str(const char *str)
{
	printf(str);
	fflush(stdout);
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, mp_uint_t len)
{
	fwrite(str, 1, len, stdout);
	fflush(stdout);

	return len;
}

void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len)
{
    fwrite(str, 1, len, stdout);
	fflush(stdout);
}

mp_uint_t mp_hal_ticks_cpu(void)
{
    return (mp_uint_t)get_system_ticks();
}

mp_uint_t mp_hal_ticks_ms(void)
{
    TickType_t tick;

    if (__get_IPSR() == 0) {
        tick = xTaskGetTickCount();
    }
    else {
        tick = xTaskGetTickCountFromISR();
    }

    return (mp_uint_t)(portTICK_PERIOD_MS * tick);
}

mp_uint_t mp_hal_ticks_us(void)
{
    return (mp_uint_t)get_system_us();
}

uint64_t mp_hal_time_ns(void)
{
	double tick = (double)get_system_ticks();
	uint64_t ns = (uint64_t)(tick * s_per_ns);

	return ns;
}

mp_lexer_t *mp_lexer_new_from_file(qstr filename)
{
    mp_raise_OSError(MP_ENOENT);

    return NULL;
}

void nlr_jump_fail(void *val)
{
	LOGE("NLR jump failed, val: 0x%p", val);

    TaskHandle_t task = xTaskGetCurrentTaskHandle();
    LOGE("Task: %s, stack free: %lu words", pcTaskGetName(task), uxTaskGetStackHighWaterMark(task));

    __disable_irq();
	__BKPT(0);

	while (1) {}
}

#if MICROPY_ENABLE_GC
void gc_collect(void) 
{
    gc_collect_start();
    gc_helper_collect_regs_and_stack();
    gc_collect_end();
}
#endif
