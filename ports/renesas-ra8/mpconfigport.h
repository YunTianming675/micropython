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

#if MICROPY_ENABLE_GC
#ifndef MICROPY_HEAP_SIZE
#define MICROPY_HEAP_SIZE					(128 * 1024)
#endif
#endif

#ifndef MP_STATE_PORT
#define MP_STATE_PORT 						MP_STATE_VM
#endif

typedef long mp_off_t;

#endif /* #if __MPCONFIGPORT_H */
