/**
 * @file    mpconfigport.h
 * @brief   MicroPython port renesas-ra8 configuration files
 * @note	All configurations are wrapped with conditional compilation macros.
 * 			The preferred configuration file location is mpconfigboard.h
 * 			Sort macro in alphabetical order, unless they have strong relevance or are part of a secondary configuration.
 */
#ifndef __MPCONFIGPORT_H
#define __MPCONFIGPORT_H

#include <alloca.h>
#include "mpconfigboard.h"

#ifndef MICROPY_ENABLE_GC
#define MICROPY_ENABLE_GC					1
#endif

#ifndef MICROPY_FLOAT_IMPL
#define MICROPY_FLOAT_IMPL                  MICROPY_FLOAT_IMPL_DOUBLE
#endif

#if MICROPY_ENABLE_GC
#ifndef MICROPY_HEAP_SIZE
#define MICROPY_HEAP_SIZE					(128 * 1024)
#endif
#endif

#ifndef MICROPY_LONGINT_IMPL
#define MICROPY_LONGINT_IMPL                MICROPY_LONGINT_IMPL_MPZ
#endif

#ifndef MICROPY_PY_SYS_PLATFORM
#define MICROPY_PY_SYS_PLATFORM             "renesas-ra8"
#endif

#ifndef MP_SSIZE_MAX
#define MP_SSIZE_MAX                        __INT32_MAX__
#endif

#ifndef MP_STATE_PORT
#define MP_STATE_PORT 						MP_STATE_VM
#endif

typedef long mp_off_t;

#endif /* #if __MPCONFIGPORT_H */
