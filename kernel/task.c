#include "kernel.h"
#include "kernel_internal.h"
#include <stdint.h>
#include <sys/_intsup.h>

/* sp 必须位于首字段，port_asm.s 按偏移 0 保存 PSP。 */
_Static_assert(offsetof(tcb_t, sp) == 0, "TCB.sp must be the first member");

tcb_t * volatile g_current;
volatile uint32_t g_rtos_start;
tcb_t * volatile g_stack_fault_task  = NULL;
tcb_t task_idle;
static uint32_t idle_stack[IDLE_STACK_WORDS] __attribute__((aligned(8)));

static tcb_t *pick_next(void);
static void task_stack_check(const tcb_t *task);

static void idle_entry(void *arg)
{
    (void)arg;
    while (1)
    {
        port_idle();        /* M3 真的停机，等下一个中断 */
        task_yield();   /* 醒了看看有没有活儿 */
    }
}

void task_prepare(tcb_t *t, uint32_t *stack_base, uint32_t stack_words,
              void (*entry)(void *), void *arg, uint32_t prio)
{
  if (t == NULL || entry == NULL || stack_base == NULL 
      || stack_words < STACK_MIN_WORDS || (stack_words & 1) != 0 ||
      ((uintptr_t)stack_base & 7) != 0 || prio >= MAX_PRIORITY)
  {
    kernel_panic();
  }

  t->stack_base = stack_base;
  t->stack_top = stack_base + stack_words;

  for(uint32_t i = 0; i < stack_words; ++i)
  {
    stack_base[i] = STACK_FILL_VALUE;
  }

  for(uint32_t i = 0; i < STACK_GUARD_WORDS; ++i)
  {
    stack_base[i] = STACK_GUARD_VALUE;
  }

  t->sp = port_stack_init(t->stack_top, entry, arg);
  t->prio = prio;
  t->base_prio = prio;
  t->state = TASK_READY;
  t->wake_tick = 0;

  t->delay_next = NULL;
  t->ready_prev = NULL;
  t->ready_next = NULL;
  t->ready_queued = 0;

  t->wait_next = NULL;
  t->waiting_sem = NULL;
  t->wait_result = SEM_TIMEOUT;
  t->timeout_active = 0;

  t->owned_mutex = NULL;
  t->waiting_mutex = NULL;

  t->waiting_queue = NULL;

  task_stack_check(t);
  /* 初始化即注册，应用无需接触内核就绪队列。 */
  ready_add(t);
}

void task_init(tcb_t *t, uint32_t *stack_base, uint32_t stack_words, void (*entry)(void *), void *arg, uint32_t prio)
{
  if(g_rtos_start != 0)
  {
    kernel_panic();
  }

  task_prepare(t, stack_base, stack_words, entry, arg, prio);
}

int task_restart(tcb_t *t, void (*entry)(void *), void *arg)
{
  if(g_rtos_start == 0 || port_get_ipsr() != 0 || port_get_primask() != 0 || t == NULL ||
    t == &task_idle || entry == NULL)
    {
      kernel_panic();
    }

  uint32_t irq_state = task_enter_critical();

  if(t == g_current || t->state != TASK_EXITED)
  {
    task_exit_critical(irq_state);
    return 0;
  }

  uint32_t *stack_base = t->stack_base;
  uint32_t stace_words = (uint32_t)(t->stack_top - t->stack_base);
  uint32_t prio = t->base_prio;

  task_prepare(t, stack_base, stace_words, entry, arg, prio);
  task_yield();
  task_exit_critical(irq_state);
  return 1;
}

void rtos_start(void)
{
  if (g_rtos_start != 0U || port_get_ipsr() != 0U ||
      port_get_primask() != 0U)
  {
    kernel_panic();
  }

  task_init(&task_idle, idle_stack, IDLE_STACK_WORDS,
            idle_entry, NULL, 0U);

  g_current = NULL;
  g_current = pick_next();
  task_stack_check(g_current);
  port_start_first_task();
}

static tcb_t *pick_next(void)
{
  int priority = ready_highest_priority();

  if(priority < 0)
  {
    return &task_idle;
  }

  tcb_t *head = ready_first((uint32_t)priority);

  if(g_current != NULL &&
    g_current->state == TASK_READY &&
    g_current->ready_queued &&
    g_current->prio == (uint32_t)priority &&
    head == g_current)
  {
    ready_rotate(priority);
  }
  return ready_first((uint32_t)priority);
}

void task_yield(void)
{
  if (g_rtos_start != 0U)
  {
    port_request_switch();
  }
}

__attribute__((used, noinline)) uint32_t *rtos_switch_context(void)
{
  task_stack_check(g_current);

  g_current = pick_next();

  task_stack_check(g_current);

  return g_current->sp;
}

void task_delay(uint32_t ticks)
{
  uint32_t irq_state = task_enter_critical();
  tcb_t *current = g_current;
  if(current != NULL && current != &task_idle)
  {
    ready_remove(current);

    current->wake_tick = port_get_tick() + ticks;
    current->state = TASK_DELAYED;
    delay_list_insert(current);
    task_yield();
  }
  if(current != NULL && current != &task_idle && current->owned_mutex != NULL)
  {
    kernel_panic();
  }
  task_exit_critical(irq_state);
}

void rtos_tick(void)
{
  if(g_rtos_start == 0)
  {
    return;
  }
  uint32_t irq_state = task_enter_critical();

  delay_list_wake(port_get_tick());

  task_yield();

  task_exit_critical(irq_state);
}

static void task_stack_check(const tcb_t *task)
{
  if(task == NULL)
  {
    g_stack_fault_task = NULL;
    kernel_panic();
  }

  uintptr_t saved_sp = (uintptr_t)task->sp;
  uintptr_t usable_base = (uintptr_t)(task->stack_base + STACK_GUARD_WORDS);
  uintptr_t top = (uintptr_t)task->stack_top;

  /*
  * 此处检查的是包含软、硬件保存现场的 SP。
  * 从 SP 向上至少应容纳 16 个 word。
  */
  if((saved_sp & 7) != 0 || (saved_sp < usable_base)
     || (saved_sp > top - STACK_CONTEXT_WORDS * sizeof(uint32_t)))
  {
    g_stack_fault_task = (tcb_t *)task;
    kernel_panic();
  }

  const volatile uint32_t *guard = task->stack_base;
  for(uint32_t i = 0; i < STACK_GUARD_WORDS; i++)
  {
    if(guard[i] != STACK_GUARD_VALUE)
    {
      g_stack_fault_task = (tcb_t *)task;
      kernel_panic();
    }
  }
}

uint32_t task_stack_free_bytes(const tcb_t *task)
{
  if(task == NULL)
  {
    kernel_panic();
  }

  uint32_t irq_state = task_enter_critical();
  const volatile uint32_t *p = task->stack_base + STACK_GUARD_WORDS;
  uint32_t free_words = 0;

  while (p < task->stack_top && *p == STACK_FILL_VALUE)
  {
    ++free_words;
    ++p;
  }

  task_exit_critical(irq_state);
  return free_words * sizeof(uint32_t);
}

__attribute__((noreturn)) void task_exit(void)
{
  if(g_rtos_start == 0 || port_get_ipsr() != 0 || port_get_primask() != 0)
  {
    kernel_panic();
  }

  uint32_t irq_state = task_enter_critical();
  tcb_t *current = g_current;

  if(current == NULL || current == &task_idle)
  {
    kernel_panic();
  }

    /*
     * 当前正在执行的任务应当处于就绪队列中，
     * 并且没有尚未结束的阻塞等待。
     */

  if(current->state != TASK_READY || current->ready_queued == 0 || 
    current->waiting_sem != NULL || current->waiting_mutex != NULL || 
    current->waiting_queue != 0 || current->timeout_active != 0)
    {
      kernel_panic();
    }

    if(current->owned_mutex != NULL)
    {
      kernel_panic();
    }

    ready_remove(current);
    current->state = TASK_EXITED;

    task_yield();
    task_exit_critical(irq_state);

    for(;;)
    {
      task_yield();
    }
}
