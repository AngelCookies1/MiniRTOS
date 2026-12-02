#include "kernel.h"
#include "kernel_internal.h"
#include <stdint.h>
#include <sys/select.h>

static void event_check_task_context(event_flags_t *events, uint32_t mask)
{
    if(events == NULL || mask == 0 || g_rtos_start == 0 || port_get_ipsr() != 0 ||
        port_get_primask() != 0 || g_current == NULL || g_current == &task_idle)
    {
        kernel_panic();
    }
}

void event_flags_init(event_flags_t *events)
{
    if(events == NULL)
    {
        kernel_panic();
    }

    sem_init(&events->changed, 0);
    events->bits = 0;
    events->waiting = 0;
}

void event_flags_set(event_flags_t *events, uint32_t bits)
{
    event_check_task_context(events, bits);

    uint32_t key = task_enter_critical();
    events->bits |= bits;
    task_exit_critical(key);

    sem_give(&events->changed);
}

static void event_check_isr_context(event_flags_t *events, uint32_t bits)
{
    if(events == NULL || bits == 0 || g_rtos_start == 0 || port_get_ipsr() < 16)
    {
        kernel_panic();
    }
}

void event_flags_set_from_isr(event_flags_t *events, uint32_t bits)
{
    event_check_isr_context(events, bits);

    uint32_t key = task_enter_critical();
    events->bits |= bits;
    task_exit_critical(key);

    sem_give_from_isr(&events->changed);
}

void event_flags_wait_all(event_flags_t *events, uint32_t mask)
{
    event_check_task_context(events, mask);

    uint32_t key = task_enter_critical();

    if(events->waiting != 0)
    {
        kernel_panic();
    }
    events->waiting = 1;

    while((events->bits & mask) != mask)
    {
        task_exit_critical(key);
        sem_take(&events->changed);
        key = task_enter_critical();
    }

    events->bits &= ~mask;
    events->waiting = 0;
    task_exit_critical(key);
}

uint32_t event_flags_wait_any(event_flags_t *events, uint32_t mask)
{
    event_check_task_context(events, mask);

    uint32_t key = task_enter_critical();

    if(events->waiting != 0)
    {
        kernel_panic();
    }

    events->waiting = 1;

    while((events->bits & mask) == 0)
    {
        task_exit_critical(key);
        sem_take(&events->changed);
        key = task_enter_critical();
    }

    uint32_t matched = events->bits & mask;

    events->bits &= ~matched;
    events->waiting = 0;

    task_exit_critical(key);
    return  matched;
}

int event_flags_wait_any_timeout(event_flags_t *events, uint32_t mask, uint32_t timeout_ticks, uint32_t *matched)
{
    event_check_task_context(events, mask);

    if(matched == NULL)
    {
        kernel_panic();
        return 0;
    }

    if(timeout_ticks != SEM_WAIT_FOREVER && timeout_ticks > (uint32_t)INT32_MAX)
    {
        kernel_panic();
        return 0;
    }

    *matched = 0;

    uint32_t key = task_enter_critical();

    if(events->waiting != 0)
    {
        task_exit_critical(key);
        kernel_panic();
        return 0;
    }

    events->waiting = 1;

    uint32_t deadline = 0;

    if(timeout_ticks != SEM_WAIT_FOREVER)
    {
        deadline = port_get_tick() + timeout_ticks;
    }

    for(;;)
    {
        uint32_t hit = events->bits & mask;
        
        if(hit != 0)
        {
            events->bits &= ~hit;
            events->waiting = 0;

            task_exit_critical(key);

            *matched = hit;
            return 1;
        }

        if(timeout_ticks == 0)
        {
            events->waiting = 0;
            task_exit_critical(key);
            return 0;
        }

        uint32_t wait_ticks = SEM_WAIT_FOREVER;
        
        if(timeout_ticks != SEM_WAIT_FOREVER)
        {
            int32_t remaining = (int32_t)(deadline - port_get_tick());

            if(remaining <= 0)
            {
                events->waiting = 0;
                task_exit_critical(key);
                return 0;
            }
            wait_ticks = (uint32_t)remaining;
        }
        task_exit_critical(key);
        sem_take_timeout(&events->changed, wait_ticks);

        key = task_enter_critical();
    }
}

int event_flags_wait_all_timeout(event_flags_t *events, uint32_t mask, uint32_t timeout_ticks)
{
    event_check_task_context(events, mask);

    if(timeout_ticks != SEM_WAIT_FOREVER && timeout_ticks > (uint32_t)INT32_MAX)
    {
        kernel_panic();
        return 0;
    }

    uint32_t key = task_enter_critical();

    if(events->waiting != 0)
    {
        task_exit_critical(key);
        kernel_panic();
        return 0;
    }

    events->waiting = 1;

    uint32_t deadline = 0;

    if(timeout_ticks != SEM_WAIT_FOREVER)
    {
        deadline = port_get_tick() + timeout_ticks;
    }

    for(;;)
    {
        if((events->bits & mask) == mask)
        {
            events->bits &= ~mask;
            events->waiting = 0;

            task_exit_critical(key);
            return 1;
        }

        if(timeout_ticks == 0)
        {
            events->waiting = 0;
            task_exit_critical(key);
            return 0;
        }

        uint32_t wait_ticks = SEM_WAIT_FOREVER;

        if(timeout_ticks != SEM_WAIT_FOREVER)
        {
            int32_t remaining = (int32_t)(deadline - port_get_tick());

            if(remaining <= 0)
            {
                events->waiting = 0;

                task_exit_critical(key);
                return 0;
            }

            wait_ticks = (uint32_t)remaining;
        }

        task_exit_critical(key);
        sem_take_timeout(&events->changed, wait_ticks);

        key = task_enter_critical();
    }
}

void event_flags_clear(event_flags_t *events, uint32_t bits)
{
    event_check_task_context(events, bits);

    uint32_t key = task_enter_critical();

    events->bits &= ~bits;

    task_exit_critical(key);
}