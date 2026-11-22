#include "kernel.h"
#include "kernel_internal.h"
#include <stdint.h>


static void queue_check_context(const queue_t *queue)
{
    if (queue == NULL || port_get_ipsr() != 0U)
    {
        kernel_panic();
    }
}

static uint32_t queue_next_index(uint32_t index)
{
    index++;
    return index == QUEUE_CAPACITY ? 0U : index;
}

void queue_init(queue_t *queue)
{
    queue_check_context(queue);
    if (g_rtos_start != 0U)
    {
        kernel_panic();
    }

    queue->head = 0U;
    queue->tail = 0U;
    queue->count = 0U;
    queue->receive_wait_head = NULL;
    queue->send_wait_head = NULL;
}

/* 调用时已在临界区。优先级数值降序，同优先级按登记顺序排列。 */
static void queue_wait_insert(tcb_t **link, tcb_t *task)
{
    while (*link != NULL && (*link)->prio >= task->prio)
    {
        link = &(*link)->wait_next;
    }

    task->wait_next = *link;
    *link = task;
}

/* link 可以指向队首，也可以指向链表中间的节点链接。 */
static void queue_wake_one(queue_t *queue, tcb_t **link)
{
    tcb_t *task = *link;
    if (task == NULL)
    {
        return;
    }

    if (task->state != TASK_BLOCKED || task->waiting_queue != queue)
    {
        kernel_panic();
    }

    *link = task->wait_next;
    if (task->timeout_active != 0U)
    {
        delay_list_remove(task);
        task->timeout_active = 0U;
    }

    task->wait_next = NULL;
    task->waiting_queue = NULL;
    task->state = TASK_READY;
    ready_add(task);
    task_yield();
}

/* 由 delay_list_wake 调用：到期的是指定任务，未必是队首。 */
void queue_expire(tcb_t *task)
{
    queue_t *queue = task->waiting_queue;
    tcb_t **heads[] = {&queue->receive_wait_head, &queue->send_wait_head};

    for (uint32_t i = 0U; i < 2U; i++)
    {
        tcb_t **link = heads[i];
        while (*link != NULL && *link != task)
        {
            link = &(*link)->wait_next;
        }

        if (*link == task)
        {
            queue_wake_one(queue, link);
            return;
        }
    }
    kernel_panic();
}

//向队列内插入数据
static queue_result_t queue_push_locked(queue_t *queue, uint32_t value)
{
    if (queue->count == QUEUE_CAPACITY)
    {
        return QUEUE_FULL;
    }

    queue->buffer[queue->tail] = value;
    queue->tail = queue_next_index(queue->tail);
    queue->count++;
    queue_wake_one(queue, &queue->receive_wait_head);
    return QUEUE_OK;
}

//出队列
static queue_result_t queue_pop_locked(queue_t *queue, uint32_t *value)
{
    if (queue->count == 0U)
    {
        return QUEUE_EMPTY;
    }

    *value = queue->buffer[queue->head];
    queue->head = queue_next_index(queue->head);
    queue->count--;
    queue_wake_one(queue, &queue->send_wait_head);
    return QUEUE_OK;
}

static queue_result_t queue_send_now(queue_t *queue, uint32_t value)
{
    uint32_t irq_state = task_enter_critical();
    queue_result_t result = queue_push_locked(queue, value);
    task_exit_critical(irq_state);
    return result;
}

queue_result_t queue_send(queue_t *queue, uint32_t value)
{
    queue_check_context(queue);
    return queue_send_now(queue, value);
}

queue_result_t queue_send_from_isr(queue_t *queue, uint32_t value)
{
    if (queue == NULL || port_get_ipsr() < 16U || g_rtos_start == 0U)
    {
        kernel_panic();
    }

    return queue_send_now(queue, value);
}

queue_result_t queue_receive(queue_t *queue, uint32_t *value)
{
    queue_check_context(queue);
    if (value == NULL)
    {
        kernel_panic();
    }

    uint32_t irq_state = task_enter_critical();
    queue_result_t result = queue_pop_locked(queue, value);
    task_exit_critical(irq_state);
    return result;
}

static void queue_check_blocking_context(const uint32_t *value, uint32_t timeout_ticks)
{
    if (timeout_ticks != QUEUE_WAIT_FOREVER && timeout_ticks > (uint32_t)INT32_MAX)
    {
        kernel_panic();
    }

    if (value == NULL || g_rtos_start == 0U || port_get_primask() != 0U ||
        g_current == NULL || g_current == &task_idle)
    {
        kernel_panic();
    }
}

static void queue_check_blocking_task(const tcb_t *task)
{
    if (task->state != TASK_READY || task->ready_queued == 0U ||
        task->waiting_sem != NULL || task->waiting_mutex != NULL ||
        task->waiting_queue != NULL || task->timeout_active != 0U ||
        task->owned_mutex != NULL)
    {
        kernel_panic();
    }
}

static void queue_block_current(queue_t *queue, tcb_t **wait_head, tcb_t *current,
                                uint32_t timeout_ticks, uint32_t deadline)
{
    current->waiting_queue = queue;
    ready_remove(current);
    current->state = TASK_BLOCKED;
    queue_wait_insert(wait_head, current);

    if (timeout_ticks != QUEUE_WAIT_FOREVER)
    {
        current->wake_tick = deadline;
        current->timeout_active = 1U;
        delay_list_insert(current);
    }
    task_yield();
}

static int queue_can_transfer(const queue_t *queue, queue_op_t op)
{
    if (op == QUEUE_OP_SEND)
    {
        // 发送：队列未满
        return queue->count < QUEUE_CAPACITY;
    }
    else
    {
        // 接收：队列非空
        return queue->count != 0U;
    }
}

/* 发送时 value 指向发送参数的副本，接收时指向调用者的输出变量。 */
static queue_result_t queue_transfer_wait(queue_t *queue, uint32_t *value,
                                          uint32_t timeout_ticks, queue_op_t op)
{
    queue_check_blocking_context(value, timeout_ticks);
    uint32_t irq_state = task_enter_critical();
    tcb_t *current = g_current;
    queue_check_blocking_task(current);

    tcb_t **wait_head;
    if(op == QUEUE_OP_SEND)
    {
        wait_head = &queue->send_wait_head;
    }
    else
    {
        wait_head = &queue->receive_wait_head;
    }
    const uint32_t deadline = port_get_tick() + timeout_ticks;

    while (!queue_can_transfer(queue, op))
    {
        queue_block_current(queue, wait_head, current, timeout_ticks, deadline);
        task_exit_critical(irq_state);

        /* 恢复后先检查到期，再重新争取资源；唤醒不预留数据或空位。 */
        irq_state = task_enter_critical();
        if (timeout_ticks != QUEUE_WAIT_FOREVER && (int32_t)(port_get_tick() - deadline) >= 0)
        {
            if (queue_can_transfer(queue, op))
            {
                queue_wake_one(queue, wait_head);
            }
            task_exit_critical(irq_state);
            return QUEUE_TIMEOUT;
        }
    }

    queue_result_t result;
    if(op == QUEUE_OP_SEND)
    {
        result = queue_push_locked(queue, *value);
    }
    else
    {
        result = queue_pop_locked(queue, value);
    }
    task_exit_critical(irq_state);
    return result;
}

queue_result_t queue_receive_timeout(queue_t *queue, uint32_t *value, uint32_t timeout_ticks)
{
    if (timeout_ticks == 0U)
    {
        return queue_receive(queue, value);
    }

    queue_check_context(queue);
    return queue_transfer_wait(queue, value, timeout_ticks, QUEUE_OP_RECEIVE);
}

queue_result_t queue_receive_wait(queue_t *queue, uint32_t *value)
{
    return queue_receive_timeout(queue, value, QUEUE_WAIT_FOREVER);
}

queue_result_t queue_send_timeout(queue_t *queue, uint32_t value, uint32_t timeout_ticks)
{
    if (timeout_ticks == 0U)
    {
        return queue_send(queue, value);
    }

    queue_check_context(queue);
    return queue_transfer_wait(queue, &value, timeout_ticks, QUEUE_OP_SEND);
}

queue_result_t queue_send_wait(queue_t *queue, uint32_t value)
{
    return queue_send_timeout(queue, value, QUEUE_WAIT_FOREVER);
}
