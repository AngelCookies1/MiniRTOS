#ifndef MINIRTOS_KERNEL_H
#define MINIRTOS_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include "config.h"

/* 永久等待不登记超时；有限延时必须 <= INT32_MAX tick。 */
#define SEM_WAIT_FOREVER UINT32_MAX

#define QUEUE_WAIT_FOREVER UINT32_MAX

//消息队列的容量
#define QUEUE_CAPACITY 8U

/* TCB 暴露用于静态分配；应用只分配对象，不直接修改链表字段。 */
typedef enum
{
  TASK_READY,
  TASK_DELAYED,
  TASK_BLOCKED,
  TASK_EXITED,
} task_state_t;

typedef enum
{
  SEM_OK,
  SEM_TIMEOUT,
} sem_result_t;

typedef struct sem sem_t;
typedef struct mutex mutex_t;
typedef struct queue queue_t;

typedef struct tcb{
  uint32_t *sp; /* 栈指针，切换时保存/恢复这个 */

  uint32_t *stack_base; /* 栈数组起点，低地址 */
  uint32_t *stack_top; /* 栈数组末尾后一位置 */

  uint32_t prio; /* 优先级 */
  uint32_t base_prio;
  volatile task_state_t state; /* 状态 */
  volatile uint32_t wake_tick; /* 延时计数 */

  struct tcb *delay_next;

  struct tcb *ready_next;
  struct tcb *ready_prev;
  uint8_t ready_queued; //就绪队列状态标志
  struct tcb *wait_next;

  sem_t *waiting_sem;
  volatile sem_result_t wait_result;
  uint8_t timeout_active; //超时状态标志

  mutex_t *waiting_mutex; // 当前任务正在等待的互斥锁
  mutex_t *owned_mutex; // 当前任务持有的互斥锁链表

  queue_t *waiting_queue;  /* 当前等待发送或接收的队列 */
} tcb_t;

struct sem
{
  uint32_t count;   /* 只能为 0 或 1 */
  tcb_t *wait_head; /* 等待任务链表 */
};

struct mutex
{
  tcb_t *owner; // 当前持有锁的任务
  tcb_t *wait_head; // 等待该锁的任务链表头
  mutex_t *owner_next; // 当前任务持有的下一把锁
};

typedef enum
{
  QUEUE_OK,
  QUEUE_FULL,
  QUEUE_EMPTY,
  QUEUE_TIMEOUT,
} queue_result_t;

struct queue
{
  uint32_t buffer[QUEUE_CAPACITY];

  uint32_t head; /* 下一次读取的位置 */
  uint32_t tail; /* 下一次写入的位置 */
  uint32_t count; /* 当前消息数量 */

  tcb_t *receive_wait_head; /* 等待接收的任务链表 */
  tcb_t *send_wait_head; /* 等待发送的任务链表 */
};

typedef enum
{
    QUEUE_OP_SEND,
    QUEUE_OP_RECEIVE,
} queue_op_t;

typedef struct
{
    uint32_t slot;
    uint32_t generation;
} task_handle_t;

/* 调度启动前调用：初始化任务并加入就绪队列。栈顶须 8 字节对齐。 */
void task_init(tcb_t *task, uint32_t *stack_top, uint32_t stack_words,
               void (*entry)(void *), void *arg, uint32_t prio);
               
/* t 必须是已初始化的任务。重启成功返回 1，当前不可重启返回 0。 */
int task_restart(tcb_t *t, void (*entry)(void *), void *arg);

uint32_t task_stack_free_bytes(const tcb_t *task);

extern tcb_t * volatile g_stack_fault_task;

/* 由 main 调用一次，中断必须开启；内部创建 idle 并启动最高优先级任务。 */
__attribute__((noreturn)) void rtos_start(void);

void task_yield(void);

__attribute__((noreturn)) void task_exit(void);

/* 仅普通任务可阻塞，调用时不能持有外层临界区。 */
void task_delay(uint32_t ticks);

/*
 * 调度启动后创建一个任务。
 * 成功返回任务 TCB，任务池已满返回 NULL。
 */
tcb_t *task_create(void (*entry)(void *), void *arg, uint32_t prio);
task_handle_t task_create_handle(void (*entry)(void *), void *arg, uint32_t prio);
int task_handle_get_state(task_handle_t handle, task_state_t *out);
int task_join(task_handle_t handle);

/* SysTick 在 HAL_IncTick() 之后调用。 */
void rtos_tick(void);

/* 初始化在启动前完成；take/give 目前仅供任务调用。 */
void sem_init(sem_t *sem, uint32_t initial_count);
void sem_take(sem_t *sem);
sem_result_t sem_take_timeout(sem_t *sem, uint32_t timeout_ticks);
void sem_give(sem_t *sem);
void sem_give_from_isr(sem_t *sem);

void mutex_init(mutex_t *mutex);
void mutex_lock(mutex_t *mutex);
void mutex_unlock(mutex_t *mutex);

void queue_init(queue_t *queue);
queue_result_t queue_send(queue_t *queue, uint32_t value);
queue_result_t queue_receive(queue_t *queue, uint32_t *value);
queue_result_t queue_receive_wait(queue_t *queue, uint32_t *value);
queue_result_t queue_send_timeout(queue_t *queue, uint32_t value, uint32_t timeout_ticks);
queue_result_t queue_receive_timeout(queue_t *queue, uint32_t *value, uint32_t timeout_ticks);
queue_result_t queue_send_wait(queue_t *queue, uint32_t value);
queue_result_t queue_send_from_isr(queue_t *queue, uint32_t value);

//软件定时器数量
#define SW_TIMER_COUNT 2U

typedef void (*sw_timer_cb_t)(void *arg);

void sw_timer_init(uint32_t priority);
int sw_timer_start(uint32_t id, uint32_t ticks, sw_timer_cb_t cb, void *arg);
int sw_timer_start_periodic(uint32_t id, uint32_t period, sw_timer_cb_t cb, void *arg);
int sw_timer_cancel(uint32_t id);
int sw_timer_reset(uint32_t id, uint32_t ticks);
int sw_timer_start_from_isr(uint32_t id, uint32_t ticks, sw_timer_cb_t cb, void *arg);

typedef struct
{
  uint32_t bits;
  uint32_t waiting;
  sem_t changed;
} event_flags_t;

void event_flags_init(event_flags_t *events);
void event_flags_set(event_flags_t *events, uint32_t bits);
void event_flags_wait_all(event_flags_t *events, uint32_t mask);
uint32_t event_flags_wait_any(event_flags_t *events, uint32_t mask);
int event_flags_wait_any_timeout(event_flags_t *events, uint32_t mask, uint32_t timeout_ticks, uint32_t *matched);
int event_flags_wait_all_timeout(event_flags_t *events, uint32_t mask, uint32_t timeout_ticks);
void event_flags_set_from_isr(event_flags_t *events, uint32_t bits);
void event_flags_clear(event_flags_t *events, uint32_t bits);

#endif
