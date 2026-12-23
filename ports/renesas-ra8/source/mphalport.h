#ifndef __MPHALPORT_C
#define __MPHALPORT_C

#include "mpconfigport.h"

#define MP_HAL_STDIN_BUF        513

#ifdef __cplusplus
extern "C" {
#endif

void mp_hal_set_interrupt_char(int c);
void mp_hal_stdin_process(void);

#ifdef __cplusplus
}
#endif

#endif
