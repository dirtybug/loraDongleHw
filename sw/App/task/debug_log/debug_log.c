#include "debug_log.h"
#include "../task_io.h"
#include "../../drivers/uart_io.h"
#include "debug_uart.h"

static osMessageQueueId_t tx_queue;
static osMessageQueueId_t rx_queue;
static uart_rx_stream_t rx;

static board_io_task_t port = {
    .event = debug_log_Event,
    .rx_stream = &rx,
    .uart = LPUART2
};

__WEAK void debug_log_OnRx(const uart_rx_message_t *message)
{
    (void)message;
}

osStatus_t debug_log_Init(void)
{
    const osThreadAttr_t attributes = {
        .name = "DEBUG_LOG",
        .stack_size = 1536U
    };
    tx_queue = osMessageQueueNew(BOARD_UART_TX_QUEUE_DEPTH, sizeof(board_io_uart_msg_t), NULL);
    if (tx_queue == NULL) {
        return osErrorNoMemory;
    }
    rx_queue = osMessageQueueNew(UART_RX_QUEUE_DEPTH, sizeof(uart_rx_message_t), NULL);
    if (rx_queue == NULL) {
        (void)osMessageQueueDelete(tx_queue);
        tx_queue = NULL;
        return osErrorNoMemory;
    }
    port.queue = tx_queue;
    rx.queue = rx_queue;
    osStatus_t status = board_io_RegisterTask(IO_LOG, &port, &attributes, debug_log_Task);
    if (status != osOK) {
        (void)osMessageQueueDelete(rx_queue);
        (void)osMessageQueueDelete(tx_queue);
        rx_queue = NULL;
        tx_queue = NULL;
        port.queue = NULL;
        rx.queue = NULL;
    }
    return status;
}

void debug_log_Task(void *argument)
{
    (void)argument;
    uart_io_StartStream(&port);
    (void)debug_uart_Printf("LoRa_DualBand R2 RTX ready\r\n");
    for (;;) {
        uart_rx_message_t message;
        if (osMessageQueueGet(rx_queue, &message, NULL, 0U) == osOK) {
            debug_log_OnRx(&message);
        }
        (void)task_io_WaitAndProcess(&port, 0U);
    }
}

void debug_log_Event(board_io_event_t event)
{
    task_io_PostEvent(&port, event);
}
