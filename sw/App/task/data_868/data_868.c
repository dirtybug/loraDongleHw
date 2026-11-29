#include "data_868.h"
#include "../task_io.h"
#include "../radio_868/radio_868.h"
#include "../../drivers/uart_io.h"

static osMessageQueueId_t tx_queue;
static osMessageQueueId_t rx_queue;
static uint8_t rx_dma_buffer[UART_RX_DMA_CAPACITY];
static uart_rx_stream_t rx;

static board_io_task_t port = {
    .event = data_868_Event,
    .rx_stream = &rx,
    .uart = USART3,
    .rx = { DMA2, 2U },
    .tx = { DMA2, 3U }
};

__WEAK void data_868_OnRx(const uart_rx_message_t *message)
{
    if ((message != NULL) && (!message->damaged) && (message->length > 0U) &&
        (message->length <= RADIO_MAX_PAYLOAD)) {
        (void)radio_868_Send(message->data, (uint8_t)message->length);
    }
}

osStatus_t data_868_Init(void)
{
    const osThreadAttr_t attributes = {
        .name = "DATA_868",
        .stack_size = 1024U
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
    rx.dma_buffer = rx_dma_buffer;
    rx.timeout_bits = 116U;
    rx.queue = rx_queue;
    osStatus_t status = board_io_RegisterTask(IO_DATA868, &port, &attributes, data_868_Task);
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

void data_868_Task(void *argument)
{
    (void)argument;
    uart_io_StartStream(&port);
    for (;;) {
        uart_rx_message_t message;
        if (osMessageQueueGet(rx_queue, &message, NULL, 0U) == osOK) {
            data_868_OnRx(&message);
        }
        (void)task_io_WaitAndProcess(&port, 0U);
    }
}

void data_868_Event(board_io_event_t event)
{
    task_io_PostEvent(&port, event);
}
