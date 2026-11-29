# MiniRTOS 交接文档

## 1. 项目目标与环境

- 项目：在 STM32F103C8T6 上实现教学用 MiniRTOS，逐步完成任务切换、延时、调度、同步和中断唤醒。
- MCU：STM32F103C8T6，Cortex-M3，主频 72 MHz，RAM 20 KB，Flash 64 KB。
- 已使用外设：USART1、GPIOA（PA0/PA1）、GPIOC（PC13）、TIM2、SysTick。
- GPIO：PA0、PA1、PC13 已配置为推挽输出；LED/二极管实际亮灭取决于板级极性和接线。
- 工程路径：`D:\STM32学习\MiniRTOS`。
- 工作区路径：`D:\嵌入式`。
- CubeMX：6.18.1。
- STM32Cube 固件包：STM32Cube FW_F1 V1.8.7。
- 构建工具：CMake 4.3.1、Ninja 1.13.2、GNU Arm Embedded 14.3.1、Python 3.9.13。
- 构建产物：`build\Debug\MiniRTOS.elf` 和 `build\Release\MiniRTOS.elf`，由对应的 CMake 预设生成。

## 2. 已完成工作与结论

### 任务与上下文切换

- 通过 SVC 启动第一个任务。
- 通过 PendSV 保存和恢复任务现场。
- 支持 PSP/MSP、伪造任务初始栈帧、保存 EXC_RETURN 和 PRIMASK。
- 已完成 A/B 双任务切换。

### 延时与空闲任务

- 任务状态包含 `TASK_READY`、`TASK_DELAYED`、`TASK_BLOCKED`、`TASK_EXITED`。
- `task_delay()` 采用非忙等阻塞；`task_delay(0)` 不进入延时链表，正数延时最大为 `INT32_MAX` tick。
- SysTick 负责唤醒延时任务。
- 已有 idle 任务，空闲时执行 `__WFI()`。
- tick 到期判断使用 `(int32_t)(now - wake_tick) >= 0`，用于处理无符号 tick 回绕。

### 调度

- 支持优先级调度，优先级数字越大表示优先级越高，idle 优先级为 0。
- 就绪队列按优先级组织，使用 `ready_bitmap` 快速选择最高优先级。
- 同优先级任务支持轮转。
- 延时链表按 `wake_tick` 排序。

### 信号量

- 已实现二值信号量。
- 支持永久等待和有限超时。
- 信号量等待队列按优先级排序。
- 成功或超时通过统一清理逻辑移除等待队列和延时队列。
- 已提供 `sem_give_from_isr()`，供中断上下文释放信号量。

### 互斥锁、队列与任务生命周期

- 互斥锁支持所有权转移和直接优先级继承；当前不实现链式优先级继承。
- 消息队列支持非阻塞、永久等待和有限超时的收发，以及 `queue_send_from_isr()`。
- 入口函数返回后进入 `task_exit()`；静态任务可用 `task_restart()` 重启。
- 动态任务来自固定任务池。`task_create_handle()` 返回包含槽位和代号的句柄，槽位复用后旧句柄失效。`task_join()` 每个目标最多一个等待者，当前没有超时。
- 切换时检查保存的栈指针及栈底保护区；`task_stack_free_bytes()` 通过栈填充值估计余量。

### TIM2（历史实验）

- TIM2 由 CubeMX 初始化。
- 当前 `.ioc` 参数：`Prescaler=7199`、`Period=4999`。
- TIM2 时钟为 72 MHz 时，理论更新周期为 500 ms。
- `TIM2_IRQHandler()` 保留 CubeMX 入口并调用 `HAL_TIM_IRQHandler(&htim2)`。
- 旧版实验的 `HAL_TIM_PeriodElapsedCallback()` 调用 `sem_give_from_isr()`。当前综合测试不启动 TIM2 中断，信号量由 B 在任务上下文释放。

### 内核整理

- `main.c` 已从约 942 行整理到约 320 行。
- 内核代码已拆分到 `kernel` 目录，整理后的副本曾通过 Debug/Release 编译链接，原工程整理后也曾通过 Debug 编译链接。

## 3. 关键路径、目录结构与配置

工程主要路径：

```text
D:\STM32学习\MiniRTOS\
├─ Core\
│  ├─ Inc\main.h
│  └─ Src\
│     ├─ main.c
│     ├─ stm32f1xx_it.c
│     ├─ stm32f1xx_hal_msp.c
│     └─ stm32f1xx_hal.c
├─ Drivers\
├─ kernel\
│  ├─ config.h
│  ├─ kernel.h
│  ├─ kernel_internal.h
│  ├─ list.c
│  ├─ port.c
│  ├─ port_asm.s
│  ├─ queue.c
│  ├─ sync.c
│  ├─ task.c
│  └─ README.md
├─ build\Debug\MiniRTOS.elf
├─ build\Release\MiniRTOS.elf
├─ CMakeLists.txt
└─ MiniRTOS.ioc
```

关键启动和调度链路：

```text
main
  -> HAL_Init/SystemClock_Config/外设初始化
  -> task_init、sem_init、mutex_init、queue_init
  -> rtos_start
  -> SVC
  -> port_asm.s 恢复 PSP

SysTick_Handler
  -> HAL_IncTick
  -> rtos_tick
  -> 唤醒延时任务
  -> task_yield
  -> PendSV

TIM2_IRQHandler（历史中断唤醒实验）
  -> HAL_TIM_IRQHandler(&htim2)
  -> HAL_TIM_PeriodElapsedCallback
  -> sem_give_from_isr
  -> 唤醒等待任务并请求 PendSV
```

TIM2 配置：

```text
TIM2.Prescaler = 7199
TIM2.Period    = 4999
```

APB1 总线为 36 MHz 时，STM32F1 定时器时钟因倍频规则为 72 MHz；因此 TIM2 更新周期计算为 `72 MHz / (7199+1) / (4999+1) = 2 Hz`，即 500 ms。

## 4. 当前回归测试

当前 `Core/Src/main.c` 注册 A（生产者，优先级 1）、B（消费者，优先级 2）和 C（结果报告，优先级 1）。启动时二值信号量计数为 0，队列为空。

1. B 调用 `queue_receive_timeout(..., 20)` 等待空队列超时，增加 `demo_timeouts`，再调用 `sem_give()` 放行 A。
2. A 获得信号量后延时 5 tick，向队列发送本轮编号。B 第二次接收最多等待 200 tick，收到后核对编号；这段等待与 A 的 5 tick 延时重叠。
3. A、B 每 64 轮采样一次栈余量，完成 1024 轮后返回并进入 `TASK_EXITED`。
4. C 每 100 tick 检查 A、B 是否退出，最长等待 60 秒。两者退出后，C 确认 `demo_sent`、`demo_received`、`demo_timeouts` 都是 1024，`demo_error == 0`，A/B 栈余量已采样且非零，以及 `g_stack_fault_task == NULL`。通过时打印 `MiniRTOS: PASS`；等待超时或最终检查失败时打印 `MiniRTOS: FAIL`。

构建并烧录对应预设生成的 `build/Debug/MiniRTOS.elf` 或 `build/Release/MiniRTOS.elf`。打开 USART1 串口（115200、8N1），复位后不打断点，连续运行。HAL 的 tick 为 1 ms，每轮约 25 tick，正常约 26 秒看到结果。旧代码曾因 C 只等待 6 秒而提前报 `FAIL`；当前源码已改为 60 秒。

| 构建 | 修正后的板上结果 | A 栈余量（字节） | B 栈余量（字节） |
|---|---|---:|---:|
| Debug | 待确认 | — | — |
| Release | 待验证 | — | — |

根据实际串口输出记录结果；如已测量，填写 `a_stack_free_bytes` 和 `b_stack_free_bytes`。构建成功不等于上板通过。如果没有串口输出，先检查是否进入 `Error_Handler()`：该函数关闭中断，C 无法继续报告。A、B、C 都正常退出后，暂停时停在 `port_idle()` 属正常行为。

本测试覆盖任务延时、任务间信号量、队列接收超时、消息顺序、栈余量采样和任务退出。互斥锁竞争、ISR 唤醒、任务池复用与 `task_join()` 需要各自的专项测试。

## 5. 踩过的坑与注意事项

- 无符号 tick 比较 `now - wake_tick >= 0` 永远成立；必须比较 `(int32_t)(now - wake_tick) >= 0`。
- `(int32_t)(now - wake_tick >= 0)` 仍然错误，因为比较已在强制转换前完成。
- ready、delay、wait 三套链表指针不能混用；曾出现 `ready_next`/`delay_next` 和前后指针对应错误。
- 任务数组使用时必须避免 `g_tasks[3]` 越界；当前整理后由 `task_init()` 自动注册，不应重新引入固定数组越界。
- `SVC_Handler` 和 `PendSV_Handler` 的强定义位于 `kernel/port_asm.s`；不要让 CubeMX 生成同名强 C 定义。
- `g_rtos_start` 与 `g_rtos_started` 曾发生名称不一致并导致链接错误；当前统一使用 `g_rtos_start`。
- 初始上下文切换必须保存 EXC_RETURN 和 PRIMASK；`tcb_t` 的 `sp` 必须是第一成员，以匹配汇编偏移。
- TIM2 初始化不等于启动计数；需要调用 `HAL_TIM_Base_Start_IT(&htim2)`。
- HAL 版 TIM2 IRQ 与手写寄存器版 `TIM2_IRQHandler()` 不能同时存在。
- `sem_give_from_isr()` 不能调用普通任务版 `sem_give()`，因为普通版本拒绝 ISR 上下文。
- PA0、PC13 的 LED/二极管可能为低电平点亮；接线或极性错误会造成任务实际运行但灯不亮。
- `main.c` 文件级 `static sem_t g_task_sem` 只能在 `main.c` 使用，内核通过公开接口访问。
- 互斥锁不能在 ISR 中使用，也不允许任务持有 mutex 时调用 `task_delay()`。

## 6. 待确认的验证结果

- 记录修正报告超时后的 Debug 上板结果及 A、B 栈余量。
- 如要建立 Release 回归基线，用 Release 预设重新构建当前源码、烧录并运行同一测试，单独记录结果。
- TIM2 实测周期、互斥锁优先级继承和 ISR 唤醒等专项结果不从本次综合回归推断。
