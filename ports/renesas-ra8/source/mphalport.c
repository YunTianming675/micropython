/*================================== INCLUDES =====================================================*/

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
#include "py/mphal.h"
#include "py/ringbuf.h"
#include "py/runtime.h"
#include "py/stream.h"
#include "shared/runtime/gchelper.h"

/*================================== MACROS =======================================================*/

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

/*================================== TYPES ========================================================*/
/*================================== GLOBAL VARIABLES =============================================*/

extern TaskHandle_t repl_thread;

/*================================== LOCAL VARIABLES ==============================================*/

static volatile int s_mp_interrupt_char = -1;
static double s_per_ns = 1.0; /* The number of nanoseconds in each clock cycle */

static uint8_t s_stdin_buf[MP_HAL_STDIN_BUF] __attribute__((section(".dtcm_noinit")));
static ringbuf_t s_stdin_fifo = {
    .buf = s_stdin_buf,
    .size = MP_HAL_STDIN_BUF
};

/*================================== Private Functions Prototypes =================================*/

static int stdin_fifo_get(void);
static bool stdin_fifo_has_data(void);
static bool stdin_fifo_is_full(void);
static int stdin_fifo_put(uint8_t c);

/*================================== Private Callback Functions Prototypes ========================*/
/*================================== Public Functions =============================================*/

void mp_hal_delay_ms(mp_uint_t ms)
{
    if (__get_IPSR() != 0) {
        R_BSP_SoftwareDelay(ms, BSP_DELAY_UNITS_MILLISECONDS);
        return;
    }

    mp_uint_t start = mp_hal_ticks_ms();
    mp_uint_t elapsed = 0;
    do {
        mp_event_wait_ms(ms - elapsed);
        elapsed = mp_hal_ticks_ms() - start;
    } while (elapsed < ms);

    // An interrupt can arrive on the last tick of the wait.
    mp_event_handle_nowait();
}

void mp_hal_delay_us(mp_uint_t us)
{
    R_BSP_SoftwareDelay(us, BSP_DELAY_UNITS_MICROSECONDS);
}

void mp_hal_set_interrupt_char(int c)
{
	s_mp_interrupt_char = c;
}

void mp_hal_stdin_process(void)
{
    uint8_t c;

    while (!stdin_fifo_is_full() && CONSOLE_Read(&c, 1) == 1) {
    #if MICROPY_KBD_EXCEPTION
        if (c == s_mp_interrupt_char) {
            mp_sched_keyboard_interrupt();
            xTaskNotifyGive(repl_thread);
            continue;
        }
    #endif
        if (stdin_fifo_put(c) < 0) {
            LOGE("stdin fifo full");
        }
    }
}

int mp_hal_stdin_rx_chr(void)
{
    int c;

    c = stdin_fifo_get();
    while (c < 0) {
        mp_event_handle_nowait();
        taskYIELD();
        c = stdin_fifo_get();
    }

    return c;
}

uintptr_t mp_hal_stdio_poll(uintptr_t poll_flags)
{
    uintptr_t ret = 0;

    if ((poll_flags & MP_STREAM_POLL_RD) && stdin_fifo_has_data()) {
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

void mp_hal_wait_for_event(uint32_t timeout_ms)
{
    // MicroPython passes -1 for an indefinite wait. Keep notifications sent
    // between the pending-event check and this call.
    TickType_t ticks = timeout_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    ulTaskNotifyTake(pdTRUE, ticks);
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

/*================================== Public Callback Functions ====================================*/
/*================================== Public Implement Functions ===================================*/
/*================================== Private Functions ============================================*/

static int stdin_fifo_get(void)
{
    int ret;

    taskENTER_CRITICAL();
    ret = ringbuf_get(&s_stdin_fifo);
    taskEXIT_CRITICAL();

    return ret;
}

static bool stdin_fifo_has_data(void)
{
    bool ret;

    taskENTER_CRITICAL();
    ret = ringbuf_avail(&s_stdin_fifo) > 0;
    taskEXIT_CRITICAL();

    return ret;
}

static bool stdin_fifo_is_full(void)
{
    bool ret;

    taskENTER_CRITICAL();
    ret = ringbuf_free(&s_stdin_fifo) == 0 ? true : false;
    taskEXIT_CRITICAL();

    return ret;
}

static int stdin_fifo_put(uint8_t c)
{
    int ret;

    taskENTER_CRITICAL();
    ret = ringbuf_put(&s_stdin_fifo, c);
    taskEXIT_CRITICAL();

    return ret;
}

/*================================== Private Callback Functions ===================================*/
