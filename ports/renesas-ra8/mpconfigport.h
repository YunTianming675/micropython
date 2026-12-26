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

#ifndef MICROPY_PY_BTREE
#define MICROPY_PY_BTREE                    1
#endif

#ifndef MICROPY_PY_OS_UNAME
#define MICROPY_PY_OS_UNAME                 1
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

/********************************* File System    *********************************/

#ifndef MICROPY_READER_VFS
#define MICROPY_READER_VFS                  1
#endif

/* Berkeley DB uses the POSIX-compatible stream callbacks. */
#ifndef MICROPY_STREAMS_POSIX_API
#define MICROPY_STREAMS_POSIX_API           MICROPY_PY_BTREE
#endif

/********************************* Debug Settings *********************************/

/* Enable debugger support, but current don't have a debugger tool directly support it.
 * You have to writing a debugger tool, otherwise you can only write python code to trace code. */
#ifndef MICROPY_PY_SYS_SETTRACE
#define MICROPY_PY_SYS_SETTRACE             0
#endif

/* We can check heap memory */
#ifndef MICROPY_PY_MICROPYTHON_MEM_INFO
#define MICROPY_PY_MICROPYTHON_MEM_INFO     1
#endif

/* We can check stack memory */
#ifndef MICROPY_PY_MICROPYTHON_STACK_USE
#define MICROPY_PY_MICROPYTHON_STACK_USE    1
#endif

/* Allow set a limit for fault traceback */
#ifndef MICROPY_PY_SYS_TRACEBACKLIMIT
#define MICROPY_PY_SYS_TRACEBACKLIMIT       1
#endif

typedef long mp_off_t;

#endif /* #if __MPCONFIGPORT_H */
