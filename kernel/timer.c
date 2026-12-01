#include "kernel.h"
#include "kernel_internal.h"
#include <stdint.h>

#define SW_TIMER_STACK_WORDS 128U

static tcb_t timer_task;
static uint32_t timer_stack[SW_TIMER_STACK_WORDS] __attribute__((aligned(8)));
static sem_t timer_changed;

typedef struct
{
    uint32_t armed;
    uint32_t deadline;
    uint32_t period; /* 0：一次性；非 0：周期 */
    sw_timer_cb_t cb;
    void *arg;
}sw_timer_slot_t;

static uint32_t initialized;
static sw_timer_slot_t slots[SW_TIMER_COUNT];

static int timer_task_context(void)
{
    return initialized && g_rtos_start && port_get_ipsr() == 0 && port_get_primask() == 0 && 
        g_current != NULL && g_current != &task_idle;
}

static void sw_timer_worker(void *arg)
{
    (void)arg;
    uint32_t cursor = 0;

    for(;;)
    {
        uint32_t wait = SEM_WAIT_FOREVER;
        sw_timer_cb_t run = NULL;
        void *run_arg = NULL;
        uint32_t key = task_enter_critical();
        uint32_t now = port_get_tick();

        for(uint32_t i = 0; i < SW_TIMER_COUNT; i++)
        {
            uint32_t id = (cursor + i) % SW_TIMER_COUNT;
            sw_timer_slot_t  *slot = &slots[id];

            if(!slot->armed)
            {
                continue;
            }

            if((int32_t)(now - slot->deadline) >= 0)
            {
                run = slot->cb;
                run_arg = slot->arg;

                if(slot->period == 0)
                {
                    slot->armed = 0;
                }
                else
                {
                    uint32_t late = now - slot->deadline;
                    slot->deadline = now + (slot->period - late % slot->period);
                }

                cursor = (id + 1) % SW_TIMER_COUNT;
                break;
            }

            uint32_t remaining = slot->deadline - now;
            if(remaining < wait)
            {
                wait = remaining;
            }
        }

        task_exit_critical(key);

        if(run != NULL)
        {
            run(run_arg);
        }
        else
        {
            sem_take_timeout(&timer_changed, wait);
        }
    }
}

void sw_timer_init(uint32_t priority)
{
    if(initialized || g_rtos_start || port_get_ipsr() != 0 || port_get_primask() != 0 || 
        priority == 0 || priority >= MAX_PRIORITY)
        {
            kernel_panic();
        }

    sem_init(&timer_changed, 0);
    task_init(&timer_task, timer_stack, SW_TIMER_STACK_WORDS, sw_timer_worker, NULL, priority);
    initialized = 1;
}

static int sw_timer_arm(uint32_t id, uint32_t ticks, uint32_t period, sw_timer_cb_t cb, void *arg, int from_isr)
{
    if(id >= SW_TIMER_COUNT || cb == NULL || 
        ticks == 0U || ticks > (uint32_t)INT32_MAX)
        {
            return 0;
        }

    if(from_isr)
    {
        if(!initialized || !g_rtos_start || port_get_ipsr() < 16)
        {
            return 0;
        }
    }
    else if(!timer_task_context())
    {
        return 0;
    }
    
    uint32_t key = task_enter_critical();
    sw_timer_slot_t *slot = &slots[id];

    if(slot->armed)
    {
        task_exit_critical(key);
        return 0;
    }

    slot->cb = cb;
    slot->arg = arg;
    slot->period = period;
    slot->deadline = port_get_tick() + ticks;
    slot->armed = 1;

    task_exit_critical(key);

    if(from_isr)
    {
        sem_give_from_isr(&timer_changed);
    }
    else
    {
        sem_give(&timer_changed);
    }

    return 1;
}

int sw_timer_start(uint32_t id, uint32_t ticks, sw_timer_cb_t cb, void *arg)
{
    return sw_timer_arm(id, ticks, 0U, cb, arg, 0);
}

int sw_timer_start_periodic(uint32_t id, uint32_t period, sw_timer_cb_t cb, void *arg)
{
    return sw_timer_arm(id, period, period, cb, arg, 0);
}

int sw_timer_start_from_isr(uint32_t id, uint32_t ticks, sw_timer_cb_t cb, void *arg)
{
    return sw_timer_arm(id, ticks, 0, cb, arg, 1);
}

int sw_timer_cancel(uint32_t id)
{
    if(id >= SW_TIMER_COUNT ||!timer_task_context())
    {
        return 0;
    }

    uint32_t key = task_enter_critical();
    uint32_t was_armed = slots[id].armed;
    slots[id].armed = 0;
    task_exit_critical(key);

    if(was_armed)
    {
        sem_give(&timer_changed);
    }
    return was_armed != 0;
}

int sw_timer_reset(uint32_t id, uint32_t ticks)
{
    if(id >= SW_TIMER_COUNT || !timer_task_context() || 
    ticks == 0U || ticks > (uint32_t)INT32_MAX)
    {
        return 0;
    }

    uint32_t key = task_enter_critical();
    sw_timer_slot_t *slot = &slots[id];

    if(!slot->armed)
    {
        task_exit_critical(key);
        return 0;
    }

    slot->deadline = port_get_tick() + ticks;
    task_exit_critical(key);

    sem_give(&timer_changed);
    return 1;
}