/**
 * @file    mpconfigport.h
 * @brief   MicroPython board DNRA8P1 configuration files
 * @note	Sort macro in alphabetical order, unless they have strong relevance or are part of a secondary configuration.
 */
#ifndef __MPCONFIGBOARD_H
#define __MPCONFIGBOARD_H

#include <stdint.h>

/* Sort macro in alphabetical order, unless they have strong relevance or are part of a secondary configuration. */

#define MICROPY_CONFIG_ROM_LEVEL	MICROPY_CONFIG_ROM_LEVEL_EVERYTHING
#define MICROPY_HEAP_SIZE			(256 * 1024)
#define MICROPY_HW_BOARD_NAME       "DNRA8P1"
#define MICROPY_HW_MCU_NAME         "RA8P1"

/* File system configuration */

#define MICROPY_FATFS_ENABLE_LFN    2
#define MICROPY_FATFS_EXFAT         1
#define MICROPY_FATFS_LFN_CODE_PAGE 437
#define MICROPY_FATFS_NORTC         1
#define MICROPY_FATFS_RPATH         2
#define MICROPY_VFS                 1
#define MICROPY_VFS_FAT             1
#define MICROPY_VFS_LFS2            1

/* Random module configurasion. Need rsip support */

#define MICROPY_PY_OS_URANDOM               1
#define MICROPY_PY_RANDOM_SEED_INIT_FUNC    mp_hal_get_hw_random_u32()

#if MICROPY_PY_OS_URANDOM
uint32_t mp_hal_get_hw_random_u32(void);
#endif

/* Other configuration */

/* Only set this when ROM_LEVEL is ROM_LEVEL_EVERYTHING */
#define MICROPY_PERSISTENT_CODE_LOAD    1

#endif
