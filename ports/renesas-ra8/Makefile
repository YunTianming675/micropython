# Before include mkenv.mk, we need set CROSS_COMPILE
# We recommend using GCC that comes with e2studio installation. Or just don't want to set arm-none-eabi-gcc to your system path. So you can set variable via:
# 	1. Command line: make BOARD=... FSP_GCC=/path/to/gcc
#	2. Environment:
#		Linux  : export FSP_GCC=/path/to/gcc
#		Windows: $env:FSP_GCC=/path/to/gcc
#	3. local.mk: create a file named local.mk and place in this folder, then set FSP_GCC?=/path/to/gcc
# If you didn't set this variable, will use default arm-none-eabi-gcc
-include local.mk

ifeq ($(FSP_GCC),)
CROSS_COMPILE = arm-none-eabi-
else
CROSS_COMPILE = $(FSP_GCC)/bin/arm-none-eabi-
endif

# target gencdb need this variable to not exec make_cpu1.mk when using a dual core project.
# Otherwise some macro will incorrect
IS_GENCDB ?= false

COMPILER ?= GCC
include ../../py/mkenv.mk
include toolchain.mk

# ---------- Board selection ----------
# Before include board specific build settings, we need comfirm which board will be build
BOARD ?= DNRA8P1
BOARD_DIR = boards/$(BOARD)
include $(BOARD_DIR)/mpconfigboard.mk

ifeq ($(FSP_IS_DUAL_CORE_PROJECT),true)
BUILD = build-$(BOARD)/$(COMPILER)_CPU0
FIRMWARE_NAME = firmware_cpu0
else
BUILD = build-$(BOARD)
FIRMWARE_NAME = firmware
endif

# This makefile only make CPU0 project if it's dual core project, because only CPU0 running MicroPython
ifeq ($(FSP_IS_DUAL_CORE_PROJECT),true)
__FSP_PROJECT_DIR = $(FSP_PROJECT_DIR_CPU0)
__FSP_LD_SCRIPT = $(FSP_LD_SCRIPT_CPU0)
else
__FSP_PROJECT_DIR = $(FSP_PROJECT_DIR)
__FSP_LD_SCRIPT = $(FSP_LD_SCRIPT)
endif

# qstr definitions, we decide let it depends on each board, rather than this port
QSTR_DEFS = $(__FSP_PROJECT_DIR)/src/qstrdefsport.h

# Enable the core definitions when integrating MicroPython.
include $(TOP)/py/py.mk

# ---------- Source files ----------
FSP_SRC_DIRS := $(__FSP_PROJECT_DIR)/ra $(__FSP_PROJECT_DIR)/ra_cfg $(__FSP_PROJECT_DIR)/ra_gen $(__FSP_PROJECT_DIR)/src

ifeq ($(OS),Windows_NT)
__COMMA := ,
__EMPTY :=
__SPACE := $(__EMPTY) $(__EMPTY)
__FSP_SRC_DIRS := $(subst $(__SPACE),$(__COMMA),$(FSP_SRC_DIRS))
FSP_SRC_C := $(shell powershell -NoProfile -Command "Get-ChildItem -Path $(__FSP_SRC_DIRS) -Recurse -Filter *.c -ErrorAction SilentlyContinue | Resolve-Path -Relative | ForEach-Object { \$$_ -replace '^\\.\\\\' -replace '\\\\','/' }")
else
FSP_SRC_C := $(shell find -L $(FSP_SRC_DIRS) -type f -name '*.c' 2>/dev/null)
endif

# FSP files
SRC_C := $(FSP_SRC_C)
# Our implement files
SRC_C += source/mphalport.c
# share folder files
SRC_C += $(BOARD_DIR)/share/console.c
SRC_C += $(BOARD_DIR)/share/utils/log.c
# third folder files
SRC_C += third/perf_counter/perf_counter.c
SRC_C += third/perf_counter/perfc_port_default.c
SRC_C += third/perf_counter/perfc_port_pmu.c
SRC_C += third/SEGGER_RTT/SEGGER_RTT_printf.c
SRC_C += third/SEGGER_RTT/SEGGER_RTT.c

# MicroPython source files
SRC_C += extmod/machine_mem.c
SRC_C += extmod/modasyncio.c
SRC_C += extmod/modbinascii.c
SRC_C += extmod/modbtree.c
SRC_C += extmod/moddeflate.c
SRC_C += extmod/modhashlib.c
SRC_C += extmod/modheapq.c
SRC_C += extmod/modjson.c
SRC_C += extmod/modmachine.c
SRC_C += extmod/modmarshal.c
SRC_C += extmod/modos.c
SRC_C += extmod/modplatform.c
SRC_C += extmod/modrandom.c
SRC_C += extmod/modre.c
SRC_C += extmod/modselect.c
SRC_C += extmod/modtime.c
SRC_C += extmod/moductypes.c
SRC_C += extmod/modvfs.c
SRC_C += extmod/vfs.c
SRC_C += extmod/vfs_blockdev.c
SRC_C += extmod/vfs_fat.c
SRC_C += extmod/vfs_fat_diskio.c
SRC_C += extmod/vfs_fat_file.c
SRC_C += extmod/vfs_lfs.c
SRC_C += extmod/vfs_reader.c
SRC_C += lib/littlefs/lfs2.c
SRC_C += lib/littlefs/lfs2_util.c
SRC_C += lib/oofatfs/ff.c
SRC_C += lib/oofatfs/ffunicode.c
SRC_C += shared/libc/abort_.c
SRC_C += shared/readline/readline.c
SRC_C += shared/runtime/gchelper_generic.c
SRC_C += shared/runtime/mpirq.c
SRC_C += shared/runtime/pyexec.c
SRC_C += shared/runtime/sys_stdio_mphal.c
SRC_C += shared/timeutils/timeutils.c

# Berkeley DB backend for btree
BTREE_DIR = lib/berkeley-db-1.xx
SRC_C += $(BTREE_DIR)/btree/bt_close.c
SRC_C += $(BTREE_DIR)/btree/bt_conv.c
SRC_C += $(BTREE_DIR)/btree/bt_debug.c
SRC_C += $(BTREE_DIR)/btree/bt_delete.c
SRC_C += $(BTREE_DIR)/btree/bt_get.c
SRC_C += $(BTREE_DIR)/btree/bt_open.c
SRC_C += $(BTREE_DIR)/btree/bt_overflow.c
SRC_C += $(BTREE_DIR)/btree/bt_page.c
SRC_C += $(BTREE_DIR)/btree/bt_put.c
SRC_C += $(BTREE_DIR)/btree/bt_search.c
SRC_C += $(BTREE_DIR)/btree/bt_seq.c
SRC_C += $(BTREE_DIR)/btree/bt_split.c
SRC_C += $(BTREE_DIR)/btree/bt_utils.c
SRC_C += $(BTREE_DIR)/mpool/mpool.c

# ---------- Include paths ----------
INC += -I.
INC += -Isource
INC += -Ithird
INC += -I$(TOP)
INC += -I$(TOP)/$(BTREE_DIR)/include
INC += -I$(BUILD)
INC += -I$(BOARD_DIR)/share
INC += -I$(__FSP_PROJECT_DIR)/Debug
INC += -I$(__FSP_PROJECT_DIR)/ra/arm/CMSIS_6/CMSIS/Core/Include
INC += -I$(__FSP_PROJECT_DIR)/ra/aws/FreeRTOS/FreeRTOS/Source/include
INC += -I$(__FSP_PROJECT_DIR)/ra_cfg/aws
INC += -I$(__FSP_PROJECT_DIR)/ra_cfg/driver
INC += -I$(__FSP_PROJECT_DIR)/ra_cfg/fsp_cfg
INC += -I$(__FSP_PROJECT_DIR)/ra_cfg/fsp_cfg/bsp
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/inc
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/inc/api
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/inc/instances
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/bsp/cmsis/Device/RENESAS/Include
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/bsp/mcu/all
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/bsp/mcu/ra8p1
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/common/inc/api
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/common/primitive
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/common/private
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/common/public
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/inc/instances
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/primitive/ra_rsip_e50d
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/private/ra_rsip_e5xx
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/private/ra_rsip_e5xx/lib/common
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/private/ra_rsip_e5xx/lib/rsip/ra_rsip_e50d/inc
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/private/ra_rsip_e5xx/lib/sb_lib/inc
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/r_rsip_protected/crypto_procedures_protected/src/rsip/ra/public
INC += -I$(__FSP_PROJECT_DIR)/ra/fsp/src/rm_freertos_port
INC += -I$(__FSP_PROJECT_DIR)/ra_gen
INC += -I$(__FSP_PROJECT_DIR)/src

# ---------- Compiler flags ----------
CFLAGS += -fdata-sections
CFLAGS += -ffunction-sections
CFLAGS += -flax-vector-conversions
CFLAGS += -fmessage-length=0
CFLAGS += -fno-strict-aliasing
CFLAGS += -std=gnu99
ifeq ($(COMPILER),GCC)
CFLAGS += -fsigned-char
CFLAGS += --param=min-pagesize=0
else
CFLAGS += -fno-unroll-loops
CFLAGS += -fshort-enums
CFLAGS += -funsigned-char
CFLAGS += -mlittle-endian
endif

# Special flags depends on platform
ifeq ($(COMPILER),GCC)
ifeq ($(MCU_SERIES_CPU0),m85)
CFLAGS += -mthumb -mfloat-abi=hard -mcpu=cortex-m85+nopacbti
endif
else
ifeq ($(MCU_SERIES_CPU0),m85)
CFLAGS += -mthumb -mfloat-abi=hard -mcpu=cortex-m85
endif
endif

# Warning flags
CFLAGS += -Wall
CFLAGS += -Wdouble-promotion
CFLAGS += -Wfloat-conversion
CFLAGS += -Wno-double-promotion
CFLAGS += -Wno-format-truncation
ifeq ($(COMPILER),GCC)
CFLAGS += -Wno-stringop-overflow
else
CFLAGS += -Wno-format-security
endif

# Macro
CFLAGS += -D_RA_CORE=CPU0
CFLAGS += -D_RA_ORDINAL=1
CFLAGS += -D_RENESAS_RA_
CFLAGS += -D__CONSOLE_DEBUG=1
CFLAGS += -D__PERFC_CFG_DISABLE_DEFAULT_SYSTICK_PORTING__=1
CFLAGS += -D__PERFC_CFG_PORTING_INCLUDE__=\"perf_counter/perfc_port_pmu.h\"
CFLAGS += -D__PERFC_USE_PMU_PORTING__=1
CFLAGS += -DBOARD=$(BOARD)
CFLAGS += -DBUFFER_SIZE_UP=8000
CFLAGS += -DCONSOLE_CFG_USE_RPMSG=1
CFLAGS += -DFFCONF_H=\"lib/oofatfs/ffconf.h\"
CFLAGS += -DLOG_CFG_HAS_STDIO=0
CFLAGS += -DLOG_CFG_EN_SEGGER_RTT=1
CFLAGS += -DSEGGER_RTT_SECTION=\".rtt_control_block\"
CFLAGS += -DSEGGER_RTT_BUFFER_SECTION=\".rtt_share\"

# As same as extmod/extmode.mk
CFLAGS += -DLFS2_NO_MALLOC
CFLAGS += -DLFS2_NO_DEBUG
CFLAGS += -DLFS2_NO_WARN
CFLAGS += -DLFS2_NO_ERROR
CFLAGS += -DLFS2_NO_ASSERT
CFLAGS += -DLFS2_DEFINES=extmod/littlefs-include/lfs2_defines.h

# Berkeley DB configuration
CFLAGS += -DBERKELEY_DB_CONFIG_FILE=\"extmod/berkeley-db/berkeley_db_config_port.h\"

# Optimization
CFLAGS += -O2
CFLAGS += -g

# Last, plus include path
CFLAGS += $(INC)

# ---------- Linker flags ----------
ifeq ($(COMPILER),GCC)
ifeq ($(MCU_SERIES_CPU0),m85)
LDFLAGS += -mthumb -mfloat-abi=hard -mcpu=cortex-m85+nopacbti
endif
LDFLAGS += --specs=nano.specs
else
LDFLAGS += -mthumb -mfloat-abi=hard -mcpu=cortex-m85
endif

LD_SEARCH_DIRS = $(sort $(__FSP_PROJECT_DIR)/Debug $(__FSP_PROJECT_DIR)/script)
LDFLAGS += $(addprefix -L,$(LD_SEARCH_DIRS))
LDFLAGS += -T $(__FSP_LD_SCRIPT)
LDFLAGS += -Wl,-Map=$@.map -Wl,--cref -Wl,--gc-sections

# ---------- QSTR sources (for string interning) ----------
SRC_QSTR += extmod/machine_mem.c
SRC_QSTR += extmod/modasyncio.c
SRC_QSTR += extmod/modbinascii.c
SRC_QSTR += extmod/modbtree.c
SRC_QSTR += extmod/moddeflate.c
SRC_QSTR += extmod/modhashlib.c
SRC_QSTR += extmod/modheapq.c
SRC_QSTR += extmod/modjson.c
SRC_QSTR += extmod/modmachine.c
SRC_QSTR += extmod/modmarshal.c
SRC_QSTR += extmod/modos.c
SRC_QSTR += extmod/modplatform.c
SRC_QSTR += extmod/modrandom.c
SRC_QSTR += extmod/modre.c
SRC_QSTR += extmod/modselect.c
SRC_QSTR += extmod/modtime.c
SRC_QSTR += extmod/moductypes.c
SRC_QSTR += extmod/modvfs.c
SRC_QSTR += extmod/vfs.c
SRC_QSTR += extmod/vfs_reader.c
SRC_QSTR += extmod/vfs_blockdev.c
SRC_QSTR += extmod/vfs_fat.c
SRC_QSTR += extmod/vfs_fat_diskio.c
SRC_QSTR += extmod/vfs_fat_file.c
SRC_QSTR += extmod/vfs_lfs.c
SRC_QSTR += shared/readline/readline.c
SRC_QSTR += shared/runtime/mpirq.c
SRC_QSTR += shared/runtime/pyexec.c
SRC_QSTR += shared/runtime/sys_stdio_mphal.c

# ---------- Object files ----------
PORT_OBJ = $(addprefix $(BUILD)/, $(SRC_C:.c=.o))
OBJ = $(PY_O)
OBJ += $(PORT_OBJ)
OBJ += $(addprefix $(BUILD)/, $(SRC_O))

# Suppress warnings for the FreeRTOS kernel and its Renesas port.
THIRT_SRC_C = $(filter $(__FSP_PROJECT_DIR)/ra/aws/FreeRTOS/% $(__FSP_PROJECT_DIR)/ra/fsp/src/rm_freertos_port/%,$(SRC_C))
THIRT_OBJ = $(addprefix $(BUILD)/,$(THIRT_SRC_C:.c=.o))
$(THIRT_OBJ): CFLAGS += -w

# Suppress warnings only for the legacy Berkeley DB sources.
$(BUILD)/$(BTREE_DIR)/%.o: CFLAGS += -Wno-old-style-definition -Wno-sign-compare -Wno-unused-parameter
ifeq ($(COMPILER),LLVM)
$(BUILD)/$(BTREE_DIR)/%.o: CFLAGS += -Wno-deprecated-non-prototype
endif

# ---------- Firmware targets ----------

all: $(BUILD)/$(FIRMWARE_NAME).elf $(BUILD)/$(FIRMWARE_NAME).hex $(BUILD)/$(FIRMWARE_NAME).bin

ifeq ($(IS_GENCDB),false)
ifeq ($(FSP_IS_DUAL_CORE_PROJECT),true)
all: cpu1

.PHONY: cpu1
cpu1:
	$(Q)$(MAKE) -f make_cpu1.mk BOARD="$(BOARD)" CROSS_COMPILE="$(CROSS_COMPILE)" COMPILER="$(COMPILER)" all
endif
endif

ifeq ($(COMPILER),GCC)
FSP_LD_INPUTS := $(__FSP_LD_SCRIPT) $(addprefix $(__FSP_PROJECT_DIR)/Debug/,memory_regions.ld fsp_gen.ld)
else
FSP_LD_INPUTS := $(__FSP_LD_SCRIPT) $(addprefix $(__FSP_PROJECT_DIR)/Debug/,memory_regions.lld fsp_gen.lld)
endif
$(BUILD)/$(FIRMWARE_NAME).elf: $(OBJ) $(FSP_LD_INPUTS)
	$(ECHO) "LINK $@"
	$(file >$@.in,$(LDFLAGS) -o $@ $(OBJ) $(LIBS))
	$(Q)$(CC) @"$@.in"
	$(Q)$(SIZE) $@

# Binary and hex outputs
$(BUILD)/$(FIRMWARE_NAME).bin: $(BUILD)/$(FIRMWARE_NAME).elf
	$(Q)$(OBJCOPY) -O binary $^ $@

$(BUILD)/$(FIRMWARE_NAME).hex: $(BUILD)/$(FIRMWARE_NAME).elf
	$(Q)$(OBJCOPY) -O ihex $^ $@

.PHONY: hex
hex: $(BUILD)/$(FIRMWARE_NAME).hex

# ---------- Generate compile_commands.json ----------
# Require python package: compiledb
.PHONY: gencdb
gencdb:
	compiledb -n make BOARD=$(BOARD) IS_GENCDB=true MICROPY_MPYCROSS_DEPENDENCY=
	mkdir -p $(BUILD)
	mv compile_commands.json $(BUILD)

# Include MicroPython standard rules
include $(TOP)/py/mkrules.mk
