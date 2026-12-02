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

### TIM2（当前事件测试）

- TIM2 由 CubeMX 初始化。
- 当前 `.ioc` 参数：`Prescaler=7199`、`Period=4999`。
- TIM2 时钟为 72 MHz 时，理论更新周期为 500 ms。
- `TIM2_IRQHandler()` 保留 CubeMX 入口并调用 `HAL_TIM_IRQHandler(&htim2)`。
- 当前 `HAL_TIM_PeriodElapsedCallback()` 停止 TIM2 中断，并调用 `event_flags_set_from_isr()` 设置 `EVENT_ISR`，用于验证中断上下文设置事件和任务唤醒。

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
  -> event_flags_init、task_init
  -> rtos_start
  -> SVC
  -> port_asm.s 恢复 PSP

SysTick_Handler
  -> HAL_IncTick
  -> rtos_tick
  -> 唤醒延时任务
  -> task_yield
  -> PendSV

TIM2_IRQHandler（当前事件中断测试）
  -> HAL_TIM_IRQHandler(&htim2)
  -> HAL_TIM_PeriodElapsedCallback
  -> event_flags_set_from_isr
  -> 唤醒等待任务并请求 PendSV
```

TIM2 配置：

```text
TIM2.Prescaler = 7199
TIM2.Period    = 4999
```

APB1 总线为 36 MHz 时，STM32F1 定时器时钟因倍频规则为 72 MHz；因此 TIM2 更新周期计算为 `72 MHz / (7199+1) / (4999+1) = 2 Hz`，即 500 ms。

## 4. 历史综合回归测试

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
- TIM2 实测周期和互斥锁优先级继承仍需要专项记录；当前事件测试已经覆盖 TIM2 ISR 设置事件和任务唤醒。

## 7. 当前事件标志组实现

当前 `Core/Src/main.c` 的主要测试对象是事件标志组 `g_events`，实现位于 `kernel/event.c`，公开声明位于 `kernel/kernel.h`。

### 接口

```c
void event_flags_init(event_flags_t *events);
void event_flags_set(event_flags_t *events, uint32_t bits);
void event_flags_set_from_isr(event_flags_t *events, uint32_t bits);
void event_flags_clear(event_flags_t *events, uint32_t bits);
void event_flags_wait_all(event_flags_t *events, uint32_t mask);
uint32_t event_flags_wait_any(event_flags_t *events, uint32_t mask);
int event_flags_wait_all_timeout(event_flags_t *events,
                                 uint32_t mask,
                                 uint32_t timeout_ticks);
int event_flags_wait_any_timeout(event_flags_t *events,
                                 uint32_t mask,
                                 uint32_t timeout_ticks,
                                 uint32_t *matched);
```

### 事件位语义

- `event_flags_set()` 将指定事件位置 1，多个事件位可以同时设置。
- `event_flags_set_from_isr()` 只能在中断上下文使用，通过 `sem_give_from_isr()` 唤醒等待任务。
- `event_flags_clear()` 只清除指定事件位，其他位保持不变。
- `event_flags_wait_all()` 要求 mask 中的所有位都为 1，成功后清除整个 mask。
- `event_flags_wait_any()` 等待 mask 中任意一位，返回实际匹配的位，并只清除匹配位。
- 两个带超时接口返回 1 表示成功，返回 0 表示超时。
- `event_flags_wait_any_timeout()` 通过 `matched` 返回实际匹配的事件位；超时时将 `*matched` 保持为 0。
- 超时返回时，已经设置但未满足等待条件的事件位不会被清除。
- `timeout_ticks == 0` 表示只检查当前事件位，不阻塞。
- `SEM_WAIT_FOREVER` 表示永久等待，有限超时不能超过 `INT32_MAX` tick。

### 调用上下文

普通任务接口只能从已经启动的普通任务中调用。调用时应满足：

```text
g_rtos_start != 0
port_get_ipsr() == 0
port_get_primask() == 0
g_current != NULL
g_current != &task_idle
```

中断中只能调用：

```c
event_flags_set_from_isr(&g_events, EVENT_ISR);
```

不要在中断回调中调用 `event_flags_set()`、`event_flags_clear()` 或任意等待接口。

### 当前实现限制

`event_flags_t` 通过一个 `waiting` 标志和一个二值信号量 `changed` 管理等待，因此同一个事件对象当前只允许一个任务等待。多个任务同时等待同一个事件对象会进入 `kernel_panic()`。当前实现也没有提供事件等待的取消接口。

`event_flags_wait_all_timeout()` 的每条返回路径都必须恢复临界区。成功路径必须包含：

```c
events->bits &= ~mask;
events->waiting = 0U;
task_exit_critical(key);
return 1;
```

缺少 `task_exit_critical(key)` 会使 `PRIMASK` 保持为 1，后续普通事件接口会因为 `port_get_primask() != 0` 进入 `kernel_panic()`。

## 8. 当前事件回归测试

当前测试在 `main.c` 中创建两个任务：

- `event_waiter` 优先级为 2，依次等待 `EVENT_A | EVENT_B`、`EVENT_C`、`EVENT_ISR`，测试任意位等待和超时等待。
- `event_sender` 优先级为 1，设置普通事件、启动 TIM2、等待事件超时并检查最终结果。

当前事件位定义：

```c
#define EVENT_A    (1U << 0)
#define EVENT_B    (1U << 1)
#define EVENT_C    (1U << 2)
#define EVENT_ISR  (1U << 3)
#define EVENT_D    (1U << 4)
```

TIM2 使用 `Prescaler = 7199`、`Period = 4999`，在 72 MHz 定时器时钟下约每 500 ms 触发一次。回调停止 TIM2 中断，并通过 `event_flags_set_from_isr()` 设置 `EVENT_ISR`。

测试过程包含以下检查：

1. `EVENT_A | EVENT_B` 的全量等待。
2. `EVENT_C` 的全量等待。
3. TIM2 ISR 设置 `EVENT_ISR`，普通任务接收该事件。
4. 等待 `EVENT_D` 20 tick 后正确超时。
5. `event_flags_wait_any()` 收到 `EVENT_D`，返回值为 `EVENT_D`，即 16。
6. `event_flags_wait_all_timeout()` 在缺少事件时超时，在事件补齐后成功。
7. `event_flags_clear()` 只清除指定事件位。
8. `timeout_ticks == 0` 时分别验证立即成功和立即超时。

通过条件：

```text
event_step                == 6
event_isr_seen            == 1
event_any_result          == 16
event_timer_start_result  == HAL_OK
event_test_result         == 1
g_events.bits             == 0
g_events.waiting           == 0
port_get_primask()        == 0
```

调试时如果进入 `Error_Handler()`，优先在 `kernel_panic()` 和 `event_check_task_context()` 设置断点，查看：

```gdb
p/x port_get_ipsr()
p/x port_get_primask()
p/x g_rtos_start
p/x g_current
p/x &task_idle
p/x g_events.bits
p/x g_events.waiting
bt
```

`port_get_ipsr() != 0` 表示错误地在中断上下文调用了普通接口。`port_get_primask() != 0` 表示调用时仍处于临界区，通常是某条返回路径漏掉了 `task_exit_critical()`。

Debug 和 Release 都需要分别编译、烧录和运行。只通过编译不能证明板上测试通过。

## 9. 后续工作

事件标志组的单等待者版本完成后，下一步是统一整理 `event.c` 的错误处理和注释，并将事件测试结果记录到本文件。若要扩展功能，优先设计多个等待任务的等待队列和广播唤醒语义，再修改 `event_flags_t`，不要直接移除 `waiting` 检查。



