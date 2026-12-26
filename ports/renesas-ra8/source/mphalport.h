#ifndef __MPHALPORT_C
#define __MPHALPORT_C

#include <stdint.h>
#include "mpconfigport.h"

#define MICROPY_INTERNAL_WFE(timeout_ms)    mp_hal_wait_for_event(timeout_ms)
#define MP_HAL_STDIN_BUF                    513

#ifdef __cplusplus
extern "C" {
#endif

void mp_hal_get_random(size_t n, uint8_t *buf);
void mp_hal_set_interrupt_char(int c);
void mp_hal_stdin_process(void);
void mp_hal_wait_for_event(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
