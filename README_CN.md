# SiFli SDK Next

[English](README.md) | [简体中文](README_CN.md)

**SiFli SDK Next** 是面向思澈（SiFli）Arm Cortex-M33 系列 SoC 的模块化嵌入式固件开发套件，围绕 **Bazel（Bzlmod）** 构建系统与 **一切皆组件（Everything is a Component）** 的设计思想构建。

在 `product.yaml` 中选择芯片料号或开发板，在 `BUILD.bazel` 中添加所需的驱动和板级支持库，再用 C 代码打开设备。SDK 既支持独立应用，也支持包含共享内存、引导程序或低功耗蓝牙控制器的多镜像产品。

## 核心能力

- **SDK 组件和工程本地组件**都可以是普通的 Bazel 库。可选的 `component.yaml` 契约支持 Draft 2020-12 JSON Schema 参数校验、CEL 派生值与断言检查、条件特性开关以及资源声明。构建系统检查各镜像已声明的资源冲突，应用自行管理直接通过 C 代码打开的外设。
- **使用 Bazel 构建多核固件**。Bzlmod 和 Starlark 平台转换让每个镜像拥有独立的目标平台、ABI、运行时和自动生成的链接脚本。OpenSiFli Arm GCC 14.2.1 与可选的 Arm Toolchain for Embedded（ATfE）Clang 23.1.0 共享同一套 Arm sysroot，默认使用 Picolibc 1.8.12。
- **[选择第三方依赖](docs/build-and-configuration.md#third-party-sources)**。应用可在 `MODULE.bazel` 中为 CMSIS、FreeRTOS、RTX5、TLSF、CoreMark、SiFli-Bluetooth、LVGL 或 Picolibc sysroot 分别选择 SDK 维护的版本、带校验值的归档文件或本地目录。所有镜像共享每项选择。参见 [FreeRTOS 示例](examples/freertos/deps.MODULE.bazel)。
- **按镜像选择运行时**。FreeRTOS（默认）、CMSIS-RTX5 和裸机运行时使用相同的 API（`sf_entry`、`sf_runtime_start`、`sf_sleep_ms`、`sf_mutex_t`）。两个内核都为每个线程提供独立的 Picolibc 线程局部存储（TLS）。
- **芯片模型驱动的硬件抽象**：
  - 通过 **SiliconSchema** 维护机器可读的芯片元数据（引脚复用、内存视图、SiP Flash/PSRAM 与封装引脚定义）。
  - 通过 [Pinmux](docs/pinmux.md) 在 C 代码中配置引脚功能和电气属性。可用引脚由选定的芯片料号决定。
  - 通过 **SiFli LL**（`SF32LB52`、`SF32LB57` 与 `SF32LB58`）提供零开销的 `static inline` 寄存器级访问。
  - SF32LB52、SF32LB57 和 SF32LB58 的 HCPU 均有四路独立的 **I²C1–4** 总线，支持轮询和可取消的中断传输。**SHT30** 温湿度传感器和 **AW9523** 扩展芯片驱动使用已打开的总线句柄和 7 位地址。每个设备可以沿用总线默认速率，也可以单独指定 100 或 400 kHz。
  - **SPI1–2** 和 **USART1–3** 支持轮询、阻塞 DMA 发送、单次异步和循环传输。SF32LB52/SF32LB58 使用 DMAC1、SF32LB57 使用 GPDMA1 的 8 个通道。
  - **GPIO1** 支持输入、推挽输出和边沿中断。[其他 HCPU 外设](docs/peripherals.md) 包括定时器、PWM、输入捕获、[正交编码器](docs/capture.md#quadrature-encoders)、RTC、看门狗、硬件 CRC、芯片 ID 和硬件随机数。
  - [模拟采样](docs/analog.md)支持 GPADC 和片上温度传感器。[数字音频](docs/audio.md)支持 PDM 和 I²S。[SD 卡驱动](docs/peripherals.md#sd-memory-cards)支持单线和四线扇区读写。
  - **[可编程 I/O](docs/ptm.md)** 使用 SF32LB57 的四个 PTM1 内核，提供 PTM 语言编译器和汇编器，FIFO 可由 DMA 读写。
  - **[压缩图像](docs/ezip.md)** 使用 SF32LB52、SF32LB57 和 SF32LB58 的 EZIP 解码器。构建时压缩 PNG 文件，也支持 GIF 和 APNG 动画。解码器把图像或动画的一帧写入内存，期间 CPU 可以休眠。
  - **[Display 与 LVGL](docs/display.md)** 通过统一的像素接口支持 QSPI 异步传输和 DPI 换帧。两个 SF32LB57-LCD 示例均使用双缓冲。屏幕驱动与 LVGL 也可各自独立使用。每个镜像可以为所选的 LVGL 源码[提供自己的 `lv_conf.h`](docs/display.md#configure-lvgl)。
- **内存、缓存与外部 PSRAM 管理**：内置多内存池 **TLSF** 动态内存分配器，支持按能力与 DMA 主设备约束分配内存并无缝接管 libc（`malloc`/`free`/`aligned_alloc`）；应用默认带有[一个堆](docs/runtime-and-memory.md#default-heap)，使用剩余的 SRAM；提供 Armv8-M **MPU** 与 L1 缓存策略静态校验，以及 144 MHz **MPI1 PSRAM**（HyperBus 或 Xccela）初始化与多池切分。
- **双核低功耗蓝牙（Bluetooth LE）**：支持在 HCPU NOR 应用中嵌入独立链接的 LCPU 蓝牙控制器 ROM 扩展镜像，涵盖 RF 全校准、硬件补丁表、IPC H4 HCI 传输、轻量级独立 BLE 广播/扫描器，以及静态运行于 FreeRTOS 之上的 **Zephyr BLE Host**（完整 GAP/GATT/ATT/L2CAP 协议栈）。
- **NOR Flash 分区启动与烧录**：支持声明式 `ptab v3` 分区表、`ftab.bin` 引导表生成、支持 MPI2 NOR（96 MHz）或 MPI3 NOR（72 MHz）的二级引导程序（BL2）、稀疏烧录清单 `flash.json`、带可选备份与回读校验的 `sftool` 烧录流程，以及基于串口调试链路的易失性 SRAM 运行模式。
- **全链路自动化测试体系**：覆盖带硬件 Mock 的主机端 C 单元测试、Python 配置与工具链单元测试、Unicorn Cortex-M33 二进制指令仿真测试、QEMU 虚拟开发板执行，以及支持 `console`/`unity`/`pytest` 测试框架和逻辑分析仪、PPK2 功耗分析仪、USB 主机观测与无线对端仪器的 **Lab Agent** 硬件在环（HIL）测试平台。

## 支持的目标平台与运行时

仅面向芯片构建 SRAM 镜像时，可参考 [minimal](examples/minimal/product.yaml)，使用 `part: sf32lb57gyd7n6`，也可选择其他受支持的 SF32LB52、SF32LB57 或 SF32LB58 料号。使用开发板时，填写 `board: sf32lb57-lcd`、`board: sf32lb58-core`、`board: sf32lb52-lcd`、`board: mosaico`、`board: nano` 或 `board: lab`。`part` 和 `board` 二选一。

每块板的[开发板配置](components/boards/sf32lb57-lcd/board.yaml)和 [BSP 库](components/boards/sf32lb57-lcd/BUILD.bazel)都放在 `components/boards/<board>/` 下。项目也可以按同样的目录结构添加[自己的开发板](docs/build-and-configuration.md#authoring-a-project-board)。选择开发板会引入构建参数，不会自动打开外设。SF32LB57-LCD 应用可按需链接 I²C、RGB、外接 SPI、数字麦克风、SD 卡、显示屏、PSRAM 初始化或串口控制台对应的独立 Bazel 目标。BSP 或应用在 C 代码中指定接线。句柄归属和接线见 [Hardware & Silicon](docs/hardware-and-silicon.md)。

| 开发板 | SoC / 芯片型号 | 核心与 ABI | 支持的运行时 | 主要特性 |
| --- | --- | --- | --- | --- |
| **`sf32lb57-lcd`**（`SF32LB57-DevKit-LCD`） | `SF32LB57`（`SF32LB57GYD7N6`，N16R16） | HCPU（`aapcs_vfp`）、LCPU（`aapcs_soft`） | HCPU：FreeRTOS、bare-metal、RTX5<br>LCPU：bare-metal | 16 MiB MPI2 NOR XIP、16 MiB MPI1 PSRAM、12–240 MHz HCLK、双核 BLE、GPDMA1、SPI1、I²C1、USART1、AW9523 RGB LED |
| **`sf32lb58-core`**（`SF32LB58-DevKit-Core`） | `SF32LB58`（`SF32LB586VDD36`） | HCPU（`aapcs_vfp`）、LCPU（`aapcs_soft`） | HCPU：FreeRTOS、bare-metal、RTX5<br>LCPU：bare-metal | 双路 16 MiB MPI1/MPI2 x16 HPI PSRAM、12–240 MHz HCLK、C-Bus ITCM、DMAC1、EXTDMA、USART1、I²C4 |
| **`mosaico`**（Mosaico 核心板） | `SF32LB57`（`SF32LB57EYBBN6`） | HCPU（`aapcs_vfp`） | FreeRTOS、bare-metal、RTX5 | 16 MiB MPI3 NOR XIP、12–240 MHz HCLK、480 × 480 CO5300 屏、I²C2、USART1、TCA9555 电源控制 |
| **`sf32lb52-lcd`**（`SF32LB52-DevKit-LCD`） | `SF32LB52`（`SF32LB525UC6`，N16R8） | HCPU（`aapcs_vfp`） | FreeRTOS、bare-metal、RTX5 | 16 MiB MPI2 NOR XIP、12–240 MHz HCLK、USART1 控制台 |
| **`nano`**（`SF32LB52-DevKit-Nano`） | `SF32LB52`（`SF32LB52JUD6`） | HCPU（`aapcs_vfp`） | bare-metal、FreeRTOS、RTX5 | HP SRAM 执行，`PA41` 和 `PA42` 可用作 GPIO1 输出或 I²C1 总线 |
| **`lab`**（QEMU 虚拟板） | Arm MPS2-AN505（`mps2_an505`） | `main`（`aapcs_vfp`） | FreeRTOS、bare-metal、RTX5 | 通过 `qemu-system-arm` 与 Arm Semihosting 离线运行 Cortex-M33 固件 |

## 快速开始

### 环境依赖

- 已安装 Git 和 [uv](https://docs.astral.sh/uv/getting-started/installation/) 并加入 `PATH`
- 主机 C/C++ 工具链（macOS 安装 Command Line Tools，Linux 安装 GCC/Clang，Windows 安装 MSVC），用于运行主机端单元测试
- 可选：安装 `qemu-system-arm`，用于运行虚拟开发板与 `sdk.py verify`

### 1. 安装并激活开发环境

在 SDK 根目录运行安装脚本。脚本会配置 Python 3.14 环境并初始化 SiliconSchema 子模块。[默认安装配置](tools/tools.json)包含 Bazel、`sftool`、Arm GCC 和 Picolibc。SDK 从 [`.bazelversion`](.bazelversion) 读取 Bazel 版本。每次打开终端后激活环境即可。

```sh
./install.sh
source ./export.sh
```

在 Windows 上使用 PowerShell 脚本。

```powershell
.\install.ps1
. .\export.ps1
```

SDK 示例和独立工程共享 [`~/.sifli/next/toolchains/` 下的工具链](docs/getting-started.md#what-the-installer-manages)。在 macOS 和 Linux 上，运行 `./install.sh --with-atfe` 可同时安装 GCC 和 Clang。用 `./install.sh --check` 离线检查安装，附加 `--with-atfe` 可一并检查 Clang。

如需使用国内镜像，在安装前设置 `SIFLI_SDK_MIRROR_CHINA=1`。自定义安装位置、镜像与离线安装的用法见 [Getting Started](docs/getting-started.md#installer-profiles-mirrors-and-offline-mode)。

### 2. 查看配置、构建与虚拟运行

进入示例或独立工程后，在工程目录或其任意子目录里直接运行 `sdk.py build` 即可。命令行工具会向上查找最近的 `product.yaml`，将最终产物放在它旁边的 `build/` 目录里。下面用[最小示例](examples/minimal/)试编几个目标，整个过程无需修改工程配置文件。

```sh
cd examples/minimal
sdk.py build
sdk.py set-target nano
sdk.py build                                              # Nano 的 ELF 位于 build/firmware_app.elf
sdk.py -B build/sf32lb57-lcd build --target sf32lb57-lcd  # SF32LB57-LCD XIP 产物，含 ftab.bin
sdk.py plan --target SF32LB52JUD6                         # 预览指定芯片料号的配置
sdk.py set-target --reset                                 # 恢复 product.yaml 里的默认目标
cd ../..
```

在 SDK 根目录下，`sdk.py build minimal` 和 `sdk.py -C examples/minimal build` 都会将产物放在 `examples/minimal/build/`。要[指定其他输出目录](docs/build-and-configuration.md#firmware-output-directory)，请将 `-B 路径` 或 `--build-dir 路径` 放在子命令之前。目标优先级和兼容性详见[工程与目标选择](docs/build-and-configuration.md#project-and-target-selection)。

SF32LB57-LCD、SF32LB52-LCD 和 Mosaico 的普通应用默认从 NOR Flash 原地执行（XIP）。用 `--mode sram` 可以临时构建调试镜像。`nano`、`lab` 和仅指定料号的工程默认从 SRAM 运行。详见[启动方式](docs/build-and-configuration.md#select-the-boot-mode)。默认按体积优化，需要调试时可选择 debug [构建类型](docs/build-and-configuration.md#select-the-build-type)。

```sh
cd examples/sf32lb57_lcd_lvgl
sdk.py build                            # build/ 下生成 app.bin、bootloader.bin、ftab.bin 和 flash.json
sdk.py -B build/sram build --mode sram  # 在单独的目录中保留 SRAM 版本
sdk.py -B build/debug build --build-type debug  # 用 -Og 编译，便于调试器单步和查看变量
sdk.py flash --dry-run                  # 回到默认 XIP，离线校验烧录文件
sdk.py cache info                       # 查看工作区缓存和全局下载缓存的路径及磁盘占用
cd ../..
```

在含有 `MODULE.bazel` 的工作区根目录下，Bazel 把 `.o` 等中间文件放在 `.sdk/bazel/` 中。SDK 内的示例共用这份缓存，独立工程各有一份。在工程内运行 `sdk.py clean` 只清理该工程的最终产物。[`sdk.py fullclean`](docs/build-and-configuration.md#workspace-cache-and-cleanup) 还会清理**整个工作区**的 Bazel 缓存。两条命令都保留共享工具链和全局下载缓存。

```sh
# 查看多核产品的完整解析计划
sdk.py plan dual

# 仅指定芯片料号，使用标准应用入口构建 SRAM 镜像
sdk.py build minimal

# 用三种运行时分别构建同一个 Nano SHT30 应用
sdk.py build nano_sht30 --preset baremetal
sdk.py build nano_sht30 --preset freertos
sdk.py build nano_sht30 --preset rtx5

# 预览或交互式编辑组件配置
sdk.py menu bare --set app.pulse.spare.enabled=true
sdk.py menu bare --edit

# 使用 GCC 或可选的 ATfE Clang 构建 NOR XIP 蓝牙 GATT 外设示例
sdk.py build sf32lb57_lcd_gatt
sdk.py build sf32lb57_lcd_gatt -t atfe

# 在 QEMU 虚拟 MPS2-AN505 上运行 FreeRTOS 应用
sdk.py run freertos

# 运行完整离线验证套件（Python 单元测试、Bazel 测试与 QEMU 冒烟测试）
sdk.py verify
```

[Nano 外接 SHT30](docs/hardware-and-silicon.md#nano-sht30) 时，将 SCL 接到 PA41，SDA 接到 PA42。用调试器将 `examples/nano_sht30/build/firmware_app.elf` 加载到 SRAM。待 `sf_exit_status` 为零后，查看 `sample` 即可读取测量结果，无需串口控制台。

### 3. 在 SF32LB57-DevKit-LCD 硬件上运行与烧录

SF32LB57-LCD 的 SRAM 运行命令要求镜像支持串口运行协议。`:runner` 库负责串口握手，`:blink_runner` 还提供 RGB 支持。仅指定料号的镜像由外部加载器载入 SRAM。

```sh
export PORT=/dev/cu.wchusbserialXXXXXXXX

# 探测串口调试链路与芯片信息
sdk.py probe --port "$PORT"

# 直接在内部 SRAM 中加载运行示例（不修改 NOR Flash）
sdk.py run sf32lb57_lcd --mode sram --port "$PORT"

# 检查并烧录 NOR XIP 产品（ftab.bin + bootloader.bin + app.bin）
sdk.py flash sf32lb57_lcd_gatt --dry-run
sdk.py flash sf32lb57_lcd_gatt --port "$PORT"
sdk.py run sf32lb57_lcd_gatt --port "$PORT"

# 烧录应用并查看串口输出
sdk.py flash hello --port "$PORT" --monitor
sdk.py monitor hello --port "$PORT"
```

### 4. 创建独立应用工程

使用 `--part` 可以创建指定芯片料号的最小 SRAM 应用，使用 `--example` 可以复制[示例工程一览](#示例工程一览)中的任意示例。两项都不指定时，`sdk.py init` 默认使用虚拟板 `lab` 上的 `freertos` 示例。

```sh
# 创建默认工程并在 QEMU 中运行
sdk.py init ../my_project
cd ../my_project
sdk.py run
sdk.py run --preset debug
sdk.py build --preset release

# 从最小模板创建指定料号的工程
sdk.py init ../my_chip --part SF32LB52JUD6
sdk.py build ../my_chip

# 创建包含本地组件的工程
sdk.py init ../my_instrument --example gate

# 在 SF32LB57-LCD 上使用 SDK 提供的 SHT30 驱动
sdk.py init ../my_sensor --example sf32lb57_lcd_sht30
sdk.py build ../my_sensor

# 为 SF32LB57-DevKit-LCD 创建并构建双核 GATT 外设工程
sdk.py init ../my_gatt --example sf32lb57_lcd_gatt
sdk.py build ../my_gatt
```

可以直接在新工程里修改 `main.c` 和 `product.yaml`。工程有独立的 Bzlmod 工作区，通过 `local_path_override` 中的相对路径引用当前 SDK 仓库。运行 `sdk.py build` 会采用 `.sdk-target` 中保存的本地选择。在工作区根目录运行 `bazel build //:firmware` 会使用 `product.yaml` 中的默认目标。

## 示例工程一览

| 示例 | 目标平台 | 运行时 | 演示能力 |
| --- | --- | --- | --- |
| [`bare`](examples/bare/) | `lab` | bare-metal | 最小 QEMU 脉冲示例，含一个默认停用的备用输出 |
| [`cpp`](examples/cpp/) | `lab` | bare-metal、FreeRTOS、CMSIS-RTX5 | C++ 全局构造、堆对象，以及由定时器中断释放的信号量 |
| [`freertos`](examples/freertos/) | `lab` | FreeRTOS | 两个脉冲实例，以及工程内的 [debug 和 release 预设](examples/freertos/configs/) |
| [`gate`](examples/gate/) | `lab` | FreeRTOS | 工程本地组件的逻辑输出声明与 C 绑定代码生成 |
| [`hello`](examples/hello/) | `sf32lb57-lcd`、`sf32lb52-lcd`、`mosaico`、`nano` | FreeRTOS | 通过可选的 [UART 控制台](docs/logging.md#uart-console)输出日志和 `printf`，并使用默认堆 |
| [`ezip`](examples/ezip/) | `sf32lb57-lcd`、`sf32lb52-lcd`、`mosaico`、`nano` | FreeRTOS | 以阻塞和后台方式解码[压缩图像](docs/ezip.md)及其局部区域，并播放动画 |
| [`rtx`](examples/rtx/) | `lab` | CMSIS-RTX5 | CMSIS-RTOS2 RTX5 运行时适配 |
| [`nano`](examples/nano/) | `nano` | bare-metal | SF32LB52 SRAM 应用，控制 `PA41` 输出 |
| [`nano_analog`](examples/nano_analog/) | `nano` | bare-metal | 读取内部电池监测通道原始值和芯片温度，无需外接引脚 |
| [`nano_dma`](examples/nano_dma/) | `nano` | bare-metal | 并发运行轮询和中断两种 SRAM 拷贝，校验数据及回调来源 |
| [`nano_extdma`](examples/nano_extdma/) | `nano` | bare-metal | 用 EXTDMA 填充 SRAM 并校验中断驱动的异步拷贝 |
| [`nano_i2c_async`](examples/nano_i2c_async/) | `nano` | bare-metal | 通过 I²C1 中断读取 SHT30，超时后取消传输 |
| [`nano_identity`](examples/nano_identity/) | `nano` | bare-metal | 读取 16 字节芯片 ID，把硬件随机数样本存入 SRAM |
| [`nano_pwm`](examples/nano_pwm/) | `nano` | bare-metal | GPTIM1 在 PA41 输出 1 kHz PWM，占空比从 25% 切换到 75% |
| [`nano_sht30`](examples/nano_sht30/) | `nano` | bare-metal、FreeRTOS、RTX5 | 通过 I²C1 读取外接 SHT30，在调试器中查看温湿度 |
| [`nano_timekeeping`](examples/nano_timekeeping/) | `nano` | bare-metal | 用 BTIM2 测量 LPTIM1 计数周期，读取 RTC 并保留已有设置 |
| [`light_sleep`](examples/light_sleep/) | `sf32lb57-lcd` | bare-metal | 测量 LPCLK 频率，进入[浅睡眠](docs/power.md) 500 ms 后由 LPTIM1 唤醒 |
| [`minimal`](examples/minimal/) | `sf32lb57gyd7n6` | bare-metal | 仅指定芯片料号，通过 `app_entry` 和 `sf_app_main()` 从 SRAM 启动 |
| [`direct`](examples/direct/) | `sf32lb52jud6` | bare-metal | 仅指定芯片料号，从 SRAM 启动，在自定义入口中将 GPIO1 连接到 `PA41` |
| [`pinmux52`](examples/pinmux52/) | `sf32lb52jud6` | bare-metal | 将 I²C1 的 SCL 固定到 `PA41`，在运行时指定 SDA（默认 `PA42`） |
| [`dual`](examples/dual/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | 独立双核 HCPU + LCPU SRAM 固件包 |
| [`sf32lb57_lcd`](examples/sf32lb57_lcd/) | `sf32lb57-lcd` | FreeRTOS | AW9523 RGB LED 控制与电平回读校验 |
| [`sf32lb57_lcd_audio`](examples/sf32lb57_lcd_audio/) | `sf32lb57-lcd` | bare-metal | 通过选配的 PDM 数字麦克风录制 100 ms 并报告峰值 |
| [`sf32lb57_lcd_drivers`](examples/sf32lb57_lcd_drivers/) | `sf32lb57-lcd` | FreeRTOS | 多任务并发共享 UART 与 I²C 外设句柄 |
| [`sf32lb57_lcd_rgb`](examples/sf32lb57_lcd_rgb/) | `sf32lb57-lcd` | bare-metal | 应用直接打开 I²C 和 RGB，点亮绿灯 500 ms 后恢复并释放资源，无需串口运行器 |
| [`sf32lb57_lcd_sdcard`](examples/sf32lb57_lcd_sdcard/) | `sf32lb57-lcd` | bare-metal | 读取 SD 卡容量及首扇区校验值，不写卡 |
| [`sf32lb57_lcd_sht30`](examples/sf32lb57_lcd_sht30/) | `sf32lb57-lcd` | bare-metal | 通过 I²C1 读取外接 SHT30，经串口输出温湿度 |
| [`sf32lb57_lcd_libc`](examples/sf32lb57_lcd_libc/) | `sf32lb57-lcd` | FreeRTOS / RTX5 / bare-metal | Picolibc 标准库与多任务 TLS `errno` 隔离 |
| [`sf32lb57_lcd_lvgl`](examples/sf32lb57_lcd_lvgl/) | `sf32lb57-lcd` | bare-metal | CO5300 QSPI 屏，390 × 450，两块 SRAM 缓冲区交替绘制和传输，使用 SDK 默认 LVGL 配置 |
| [`sf32lb57_lcd_lvgl_dpi`](examples/sf32lb57_lcd_lvgl_dpi/) | `sf32lb57-lcd` | bare-metal | HTM-H070A20 A01，1024 × 600，PSRAM 双帧缓冲，PWM 调光，使用[工程自带的 `lv_conf.h`](examples/sf32lb57_lcd_lvgl_dpi/config/lv_conf.h) |
| [`mosaico_lvgl`](examples/mosaico_lvgl/) | `mosaico` | FreeRTOS | 在 480 × 480 CO5300 屏上以 240 MHz 运行 LVGL 动画 |
| [`sf32lb57_lcd_memory`](examples/sf32lb57_lcd_memory/) | `sf32lb57-lcd` | FreeRTOS | TLSF 堆管理、libc 接管及对齐的 GPDMA1 SRAM 搬运 |
| [`sf32lb57_lcd_psram`](examples/sf32lb57_lcd_psram/) | `sf32lb57-lcd` | FreeRTOS | 16 MiB MPI1 PSRAM、MPU/D-Cache 策略、多池 TLSF 与 DMA 授权 |
| [`sf32lb57_lcd_dma`](examples/sf32lb57_lcd_dma/) | `sf32lb57-lcd` | FreeRTOS | GPDMA1 通道池、并发拷贝、非对齐传输与异步中断回调 |
| [`sf32lb57_lcd_ptm`](examples/sf32lb57_lcd_ptm/) | `sf32lb57-lcd` | FreeRTOS | 用 PTM 语言、汇编和 C 宏编写的 [PTM1 程序](docs/ptm.md)，覆盖多核、FIFO 与 DMA |
| [`sf32lb57_lcd_spi`](examples/sf32lb57_lcd_spi/) | `sf32lb57-lcd` | FreeRTOS | SPI1 主机模式 0–3 轮询与 DMA 回环测试，默认内部回环，可选外接跳线 |
| [`sf32lb57_lcd_async`](examples/sf32lb57_lcd_async/) | `sf32lb57-lcd` | FreeRTOS | SPI1 与 USART1 的中断驱动单次与循环 DMA 传输 |
| [`sf32lb57_lcd_coremark`](examples/sf32lb57_lcd_coremark/) | `sf32lb57-lcd` | bare-metal | 240 MHz HCLK 下的 CoreMark 基准测试，支持 NOR XIP 和 `--mode sram` |
| [`sf32lb57_lcd_flash`](examples/sf32lb57_lcd_flash/) | `sf32lb57-lcd` | FreeRTOS | 通过分区表覆盖文件调整 NOR XIP 应用的 RAM 布局 |
| [`sf32lb57_lcd_storage`](examples/sf32lb57_lcd_storage/) | `sf32lb57-lcd` | bare-metal | 在启动 NOR 上保存设置和 littlefs 文件，并演示 A/B 升级 |
| [`sf32lb57_lcd_ble`](examples/sf32lb57_lcd_ble/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | 嵌入 LCPU 控制器的双核 BLE 广播与扫描示例 |
| [`sf32lb57_lcd_gatt`](examples/sf32lb57_lcd_gatt/) | `sf32lb57-lcd` | FreeRTOS + bare-metal | 运行在 FreeRTOS 上的 Zephyr BLE Host GATT 服务端（Nordic UART Service 回显） |

## 文档导航

除本中文 README 外，所有技术文档与规范均使用英文编写：

| 文档 | 内容简介 |
| --- | --- |
| [Getting Started](docs/getting-started.md) | 环境安装、工具配置集、镜像与离线模式、编译器切换与独立工程创建 |
| [Architecture](docs/architecture.md) | 一切皆组件架构设计、多镜像 Bazel 构建管线与启动到应用的完整生命周期 |
| [Build & Configuration](docs/build-and-configuration.md) | `product.yaml`、`component.yaml`、JSON Schema/CEL 规则、`sdk.py menu`、Bazel 规则与 CLI 插件扩展 |
| [Hardware & Silicon](docs/hardware-and-silicon.md) | 开发板支持、SiliconSchema 芯片数据库、LL 寄存器头文件、CMSIS、BSP 接口与时钟系统 |
| [Pinmux](docs/pinmux.md) | 在 C 代码中选择引脚和信号、设置电气属性、检查封装并恢复引脚状态 |
| [Runtime & Memory](docs/runtime-and-memory.md) | Cortex-M33 启动与 Picolibc TLS、FreeRTOS/RTX5/裸机运行时、MPU、PSRAM 与 TLSF 内存管理 |
| [Peripheral Drivers](docs/drivers.md) | 驱动框架、DMA、I²C、SPI、UART（轮询/异步/循环 DMA）、GPIO、SHT30、AW9523 与 Pulse |
| [Clocks](docs/clock.md) | 读取时钟、运行时调整 HCLK、让驱动跟随变频以及共享 DLL2 |
| [Low Power](docs/power.md) | 浅睡眠、唤醒源、时钟保持与板级验证 |
| [HCPU Peripherals](docs/peripherals.md) | 两系列的外设支持范围、模拟采样、计时、数字音频和 SD 卡 |
| [EZIP 压缩图像](docs/ezip.md) | PNG 和 GIF 压缩、动画、解码接口、图像格式和硬件限制 |
| [Display 与 LVGL](docs/display.md) | 显示控制器、屏幕驱动、缓冲区生命周期和 LVGL 示例 |
| [Logging](docs/logging.md) | 日志级别、按 Tag 过滤、可选的 UART 控制台、自定义输出 Sink、编译期裁剪与支持的 printf 格式说明 |
| [Bluetooth LE](docs/bluetooth.md) | 双核 LCPU 控制器嵌入、RF 校准、IPC H4 HCI、BLE Beacon 与 Zephyr GATT Host |
| [Storage and Updates](docs/storage.md) | NOR 分区、掉电安全的设置存储、littlefs 与支持回滚的 A/B 升级 |
| [Flash, Boot & Benchmarking](docs/flash-and-boot.md) | `ptab v3`、`ftab.bin`、BL2 引导程序、`sftool` 烧录、SRAM 运行器与 CoreMark |
| [Flash Stub](docs/flash-stub.md) | 用于快速烧录 NOR 的 SRAM 程序与 UART 协议 |
| [Testing & Lab Automation](docs/testing.md) | 主机单元测试、Unicorn 仿真、QEMU、`sdk.py test` 与 `sdk.py lab-agent` 硬件在环测试 |
| [Component Catalog](docs/components.md) | 所有组件目录、Bazel 目标、契约与平台约束的完整参考索引 |
| [Contributing](CONTRIBUTING.md) | 贡献流程、代码规范、格式化、约定式提交与 PR 检查清单 |
| [Agent Guidelines](AGENTS.md) | 面向 AI Agent 的仓库工程规范与开发准则 |

## 开源协议

SiFli SDK Next 采用 [Apache License 2.0](LICENSE) 开源协议。第三方组件遵循其各自的许可协议（例如 [`components/memory/LICENSE.tlsf`](components/memory/LICENSE.tlsf) 及 [`MODULE.bazel`](MODULE.bazel) 中声明的上游依赖）。
