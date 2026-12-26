# 构建

使用 IDE：e2studio 2026-07, FSP 版本 6.6.0。支持两种编译器，arm-none-eabi-gcc 和 LLVM Embedded Toolchain for Arm。在开始前，还需要更新这些需要的 git 子模块：

```bash
# 在工程根目录执行
git submodule update --init lib/berkeley-db-1.xx
git submodule update --init lib/mbedtls
git submodule update --init lib/micropython-lib
```

## 生成 FSP 文件

- 打开 e2studio，将工作区设为 `ports/renesas-ra8/boards` 
- 导入工程，选择 `DNRA8P1` 目录，并注意勾选导入嵌套工程。gcc_freertos 文件夹是使用 arm-none-eabi-gcc 编译的工程，llvm_freertos 文件夹是使用 LLVM 编译的工程
- 若要使用 arm-none-eabi-gcc 编译：
    - 在左侧的项目资源管理器中选择 `mp_gcc_freertos_CPU0` 工程下的 configutation.xml，双击打开，并点击 `Generate Project Content` 
    - 在左侧的项目资源管理器中选择 `mp_gcc_freertos_CPU1` 工程下的 configutation.xml，双击打开，并点击 `Generate Project Content` 
- 若要使用 LLVM 编译
    - 在左侧的项目资源管理器中选择 `mp_llvm_freertos_CPU0` 工程下的 configutation.xml，双击打开，并点击 `Generate Project Content` 
    - 在左侧的项目资源管理器中选择 `mp_llvm_freertos_CPU1` 工程下的 configutation.xml，双击打开，并点击 `Generate Project Content` 

## make

在使用 make 编译前，推荐在 `ports/renesas-ra8` 文件夹下创建文件 `local.mk` 来保存随 e2studio 安装时随附的 arm-none-eabi-gcc 和 LLVM 工具链的路径，否则需要确保工具链在 shell 环境中可见或在 make 指令后附加 `FSP_GCC` 或 `FSP_LLVM` 变量。local.mk:

```makefile
FSP_GCC ?= /path_to_your_e2studio_install/toolchains/gcc_arm/13.2.rel1
FSP_LLVM ?= /path_to_your_e2studio_install/toolchains/llvm_arm/ATfE-22.1.0-Windows-x86_64
```

### Linux

- 在项目根目录执行，需注意 shell 中需有 Python 环境

```bash
make -C mpy-cross
```

- 进入目录 `ports/renesas-ra8`，根据要使用的编译器选择不同的指令，注意在 make 前一定要用 e2studio 生成 FSP 文件

```bash
# 使用 arm-none-eabi-gcc 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none

# 使用 LLVM 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none COMPILER=LLVM
```

- 到此已完成 make 下的编译，Makefile 还额外提供了目标生成编译数据库 `compile_commands.json`，可执行以下命令生成，Python 环境需已安装 `compiledb` 包

```bash
# 使用 arm-none-eabi-gcc 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none PYTHON=Python gencdb

# 使用 LLVM 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none COMPILER=LLVM PYTHON=Python gencdb
```

### Windows

若要使用 LLVM 进行编译，则 Windows 需要额外进行如下设置

- 在 Windows 设置中开启开发人员模式：[面向开发人员的设置 | Microsoft Learn](https://learn.microsoft.com/zh-cn/windows/advanced-settings/developer-mode) 
- 在仓库根目录执行

```bash
git config --local core.symlinks true
```

- 然后执行

```powershell
git ls-files -s -- ports/renesas-ra8/boards/DNRA8P1/llvm_freertos |
    Where-Object { $_ -match '^120000 ' } |
    ForEach-Object {
        $path = ($_ -split "`t")[1]
        git checkout-index --force -- $path
    }
```

---

- 在项目根目录执行，需注意 shell 中需有 Python 环境

```bash
make -C mpy-cross PYTHON=Python
```

- 进入目录 `ports/renesas-ra8`，根据要使用的编译器选择不同的指令，注意在 make 前一定要用 e2studio 生成 FSP 文件

```bash
# 使用 arm-none-eabi-gcc 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none PYTHON=Python

# 使用 LLVM 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none COMPILER=LLVM PYTHON=Python
```

- 到此已完成 make 下的编译，Makefile 还额外提供了目标生成编译数据库 `compile_commands.json`，可执行以下命令生成，Python 环境需已安装 `compiledb` 包

```bash
# 使用 arm-none-eabi-gcc 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none PYTHON=Python gencdb

# 使用 LLVM 编译
make BOARD=DNRA8P1 MICROPY_USE_COMPILER_PLUGIN=none COMPILER=LLVM PYTHON=Python gencdb
```

## e2studio

在 make 成功后，也可以在 e2studio 中编译

> 部分头文件必须由 MicroPython 的规则生成，因此 make 成功后，e2studio 才能构建，否则找不到部分头文件

# 烧录

以 DNRA8P1 为例，该板使用双核工程，CPU0 和 CPU1 会分别生成固件，建议使用 rfp 烧录

- 使用 rfp-cli 烧录 make + arm-none-eabi-gcc 编译的 hex 文件，在仓库根目录执行

```bash
rfp-cli -d RA -t jlink -if swd -p -v -run ports/renesas-ra8/build-DNRA8P1/GCC_CPU0/firmware_cpu0.hex ports/renesas-ra8/build-DNRA8P1/GCC_CPU1/firmware_cpu1.hex
```

- 使用 rfp-cli 烧录 make + LLVM 编译的 hex 文件，在仓库根目录执行

```bash
rfp-cli -d RA -t jlink -if swd -p -v -run ports/renesas-ra8/build-DNRA8P1/LLVM_CPU0/firmware_cpu0.hex ports/renesas-ra8/build-DNRA8P1/LLVM_CPU1/firmware_cpu1.hex
```

- 使用 rfp-cli 烧录 e2studio + arm-none-eabi-gcc 编译的 hex 文件，在仓库根目录执行

```bash
# DNRA8P1
rfp-cli -d RA -t jlink -if swd -p -v -run ports/renesas-ra8/boards/DNRA8P1/gcc_freertos/_CPU0/Debug/mp_gcc_freertos_CPU0.hex ports/renesas-ra8/boards/DNRA8P1/gcc_freertos/_CPU1/Debug/mp_gcc_freertos_CPU1.hex
```

- 使用 rfp-cli 烧录 e2studio + LLVM 编译的 hex 文件，在仓库根目录执行

```bash
# DNRA8P1
rfp-cli -d RA -t jlink -if swd -p -v -run ports/renesas-ra8/boards/DNRA8P1/llvm_freertos/_CPU0/Debug/mp_llvm_freertos_CPU0.hex ports/renesas-ra8/boards/DNRA8P1/llvm_freertos/_CPU1/Debug/mp_llvm_freertos_CPU1.hex
```

- 使用 rfp-cli 烧录时，若出现如下错误：

```bash
[Error] E1000008: An address error occurred in the device. (Command: 13, Response: D2)
```

则先执行：

```bash
rfp-cli -d RA -t jlink -if swd -erase-chip
```

这相当于 GUI 的 Initialize Device

- 若使用带 GUI 的 rfp，则在 UI 中新建工程，芯片类型选择 RA，然后选择需要烧录的固件即可

# 查看输出与日志

- 使用 minicom 查看串口输出

    > DNRA8P1 CPU0 将 stdio 重定向至串口，CPU0 的日志输出通过 SEGGER RTTViewer 通道 0 输出；CPU1 的标准输出和日志通过 SEGGER RTTViewer 通道 1 输出

```bash
# 根据实际设备修改 /dev/ttyACM1
minicom -D /dev/ttyACM1 -b 115200
```

- 使用 `JLinkRTTViewer` 查看日志，对于 DNRA8P1，`_SEGGER_RTT` 地址一般固定为 `0x221aff50`。对于通道 1，如果已打开 `JLinkRTTViewer`，则可以通过 `Logging` -> `Start Data Logging` 进行记录，要注意通道 1 的数据只能记录到文件中。
- 如果只需要查看 CPU1 的输出，可以通过 `JLinkRTTLogger` 进行，以下 RTTAddress 地址以 DNRA8P1 为例

```bash
JLinkRTTLogger -Device R7KA8P1KF_CPU0 -If SWD -Speed 4000 -RTTAddress 0x221AFF50 -RTTChannel 1 "$HOME/Documents/$(date --rfc-3339=seconds).log"
```

# 测试

在 `ports/renesas-ra8/tests` 文件夹下有针对当前 port 的 Python 测试脚本，可以直接运行这些脚本测试固件能力。所有命令默认当前处于 `ports/renesas-ra8/tests` 文件夹下。

命令示例给出的端口号务必根据实际连接进行修改，每台电脑会不一样。Windows 一般是 COM 开头，例如 `COM7`，Linux 下一般是 ttyACM 设备，例如 `/dev/ttyACM1` 

## console.py

RA8P1 有两个 CPU 核心：CPU0 - Cortex-M85 @1GHz，CPU1 - Cortex-M33 @250MHz。固件使用 CPU1 处理两个核心所有重定向到 UART 的标准输入和输出，并依赖共享内存。此脚本可测试输入输出的能力。运行测试：

```bash
python console.py COM7
```

## ctrl_c.py

测试固件对 Ctrl+C 的响应是否正常。固件对 Ctrl+C 的响应不在中断上下文，而是在普通 FreeRTOS 的任务上下文中，且使用 MicroPython 的 WFE 机制。运行测试：

```bash
python ctrl_c.py COM7
```

## run_official_test.py

> 注意：要运行此脚本，Python 环境需安装 `openpyxl` 包

运行项目根目录下的 tests 下的测试脚本并将结果保存为 xlsx，仅支持单板测试，可以用 `--list` 列出此脚本支持的测试项：

```bash
python run_official_test.py --list
basics             tests/basics
extmod             tests/extmod
extmod_hardware    tests/extmod_hardware
float              tests/float
import             tests/import
inlineasm          tests/inlineasm/thumb
io                 tests/io
micropython        tests/micropython
misc               tests/misc
net_hosted         tests/net_hosted
net_inet           tests/net_inet
stress             tests/stress
thread             tests/thread
unicode            tests/unicode
```

默认会运行全部的测试，但也可以指定要进行的测试：

```bash
# 只测试 basics
python run_official_test.py COM7 -d basics

# 测试 basics 和 extmod
python run_official_test.py COM7 -d basics extmod
```

测试结果会加上时间戳后保存到当前文件夹，也可以指定输出位置：

```bash
python run_official_test.py COM7 -o ~/Documents/result.xlsx

# 在 Windows Powershell，中，可以用 Get-Data 获取时间戳
python run_official_test.py COM7 -o ~/Documents/$(Get-Date -Format "yyyy_dd_MM_HH-mm").xlsx
```



