ifeq ($(COMPILER),GCC)
# Do nothing
else ifeq ($(COMPILER),LLVM)
# Cover compiler setting in py/mkenv.mk
ifeq ($(FSP_LLVM),)
AS := clang --target=arm-none-eabi -c
CC := clang --target=arm-none-eabi
CPP := $(CC) -E
CXX := clang++ --target=arm-none-eabi
LD := lld
OBJCOPY := llvm-objcopy
SIZE := llvm-size
STRIP := llvm-strip
AR := llvm-ar
else
AS := $(FSP_LLVM)/bin/clang --target=arm-none-eabi -c
CC := $(FSP_LLVM)/bin/clang --target=arm-none-eabi
CPP := $(CC) -E
CXX := $(FSP_LLVM)/bin/clang++ --target=arm-none-eabi
LD := $(FSP_LLVM)/bin/lld
OBJCOPY := $(FSP_LLVM)/bin/llvm-objcopy
SIZE := $(FSP_LLVM)/bin/llvm-size
STRIP := $(FSP_LLVM)/bin/llvm-strip
AR := $(FSP_LLVM)/bin/llvm-ar
endif
else
$(error Unsupoort compiler: $(COMPILER))
endif
