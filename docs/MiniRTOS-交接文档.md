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
- 构建产物：`build\Debug\MiniRTOS.elf`；已知最后时间为 2026-11-12 18:58:14。

## 2. 已完成工作与结论

### 任务与上下文切换

- 通过 SVC 启动第一个任务。
- 通过 PendSV 保存和恢复任务现场。
- 支持 PSP/MSP、伪造任务初始栈帧、保存 EXC_RETURN 和 PRIMASK。
- 已完成 A/B 双任务切换。

### 延时与空闲任务

- 任务状态包含 `TASK_READY`、`TASK_DELAYED`、`TASK_BLOCKED`。
- `task_delay()` 采用非忙等阻塞。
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

### TIM2

- TIM2 由 CubeMX 初始化。
- 当前 `.ioc` 参数：`Prescaler=7199`、`Period=4999`。
- TIM2 时钟为 72 MHz 时，理论更新周期为 500 ms。
- `TIM2_IRQHandler()` 保留 CubeMX 入口并调用 `HAL_TIM_IRQHandler(&htim2)`。
- `HAL_TIM_PeriodElapsedCallback()` 中调用 `sem_give_from_isr(&g_task_sem)`，用于唤醒任务 B。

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
│  ├─ sync.c
│  ├─ task.c
│  └─ README.md
├─ build\Debug\MiniRTOS.elf
├─ CMakeLists.txt
└─ MiniRTOS.ioc
```

关键启动和调度链路：

```text
main
  -> HAL_Init/SystemClock_Config/外设初始化
  -> task_init、sem_init、mutex_init
  -> rtos_start
  -> SVC
  -> port_asm.s 恢复 PSP

SysTick_Handler
  -> HAL_IncTick
  -> rtos_tick
  -> 唤醒延时任务
  -> task_yield
  -> PendSV

TIM2_IRQHandler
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

## 4. 当前进度与下一步

当前代码已经进入互斥锁和 TIM2 中断唤醒的联调阶段。当前 `main.c` 中：

- 任务 A 持有 `g_uart_mutex`，发送 `task A\r\n` 后解锁；当前没有延时。
- 任务 B 永久等待 `g_task_sem`，获得信号量后翻转 PC13。
- 任务 C 当前只发送一次 `task C\r\n`，没有循环。
- TIM2 的 `HAL_TIM_PeriodElapsedCallback()` 已调用 `sem_give_from_isr()`。
- 尚需确认 `HAL_TIM_Base_Start_IT(&htim2)` 是否在启动流程中调用且只调用一次；仅完成 CubeMX 初始化不会自动开始计数。

下一步按以下顺序执行：

1. 修正并检查互斥锁实现：`kernel.h` 结构体语法、加锁 owner 判断、解锁时移除正确等待者、持锁任务延时前的检查位置。
2. 重新编译 Debug 和 Release，确认 TIM2 IRQ、HAL 回调、`sem_give_from_isr()` 均正确链接，且没有重复 `TIM2_IRQHandler()`。
3. 确认启动 TIM2 中断一次，并上板验证约 500 ms 一次中断、任务 B 被唤醒、PC13 翻转、UART 输出不交叉。
4. 做互斥锁实验：两个任务竞争同一 UART mutex；验证非 owner 解锁触发内核错误；验证高优先级任务等待低优先级持有者时发生优先级继承。
5. 再考虑链式优先级继承、任务退出、栈溢出检测和动态任务管理。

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
- 当前互斥锁逻辑仍需完成修正和编译验证，不能据此宣称 mutex 已可用。

## 6. 当前未验证项

- 本次交接整理尚未修改工程代码，也未重新执行 Debug/Release 编译。
- 尚未根据当前最新文件确认 `HAL_TIM_Base_Start_IT(&htim2)` 的最终调用位置。
- 尚未完成上板测量 TIM2 实际 500 ms 周期和 B 任务唤醒计数。
- 互斥锁的优先级继承、所有权转移和错误路径仍需代码修正后验证。
