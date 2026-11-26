#ifndef MINIRTOS_CONFIG_H
#define MINIRTOS_CONFIG_H

/* 任务优先级 0..7，数字越大优先级越高；0 留给内核 idle。 */
#define MAX_PRIORITY 8
#define IDLE_STACK_WORDS 64

/* Cortex-M 中断优先级数字越小越高，与任务优先级规则相反。 */
#define PORT_SVC_PRIORITY 0U
#define PORT_SYSTICK_PRIORITY 14U
#define PORT_PENDSV_PRIORITY 15U

#define STACK_FILL_VALUE       0xA5A5A5A5U
#define STACK_GUARD_VALUE      0xDEADBEEFU
#define STACK_GUARD_WORDS      4U

/* 当前 port_stack_init() 构造 16 个 word 的初始现场。 */
#define STACK_CONTEXT_WORDS    16U

/*
 * 另留 16 个 word 作为最低运行余量。
 * 这只是初始化下限，不代表该大小足够运行所有任务。
 */
#define STACK_MIN_WORDS (STACK_GUARD_WORDS + STACK_CONTEXT_WORDS + 16U)

#if MAX_PRIORITY < 2 || MAX_PRIORITY > 32
#error "MAX_PRIORITY must be between 2 and 32"
#endif

/* 运行时任务池 */
#define TASK_POOL_SIZE        2U
#define TASK_POOL_STACK_WORDS 128U

#endif
