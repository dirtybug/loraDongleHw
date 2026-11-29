#include "at_control.h"
#include "../task_io.h"
#include "../../drivers/uart_io.h"
#include "../../protocol/at/at.h"
#include <string.h>

static osMessageQueueId_t tx_queue;
static osMessageQueueId_t rx_queue;
static uint8_t rx_dma_buffer[UART_RX_DMA_CAPACITY];
static uart_rx_stream_t rx;

static at_parser_t parser;
static uart_rx_message_t input;
static uint16_t input_offset;
static const char *reply;

static board_io_task_t port = {
    .event = at_control_Event,
    .rx_stream = &rx,
    .uart = USART1,
    .rx = { DMA1, 5U },
    .tx = { DMA1, 6U }
};

static const char *at_control_next_reply(void)
{
    if (input_offset == input.length) {
        if (osMessageQueueGet(rx_queue, &input, NULL, 0U) != osOK) {
            return NULL;
        }
        input_offset = 0U;
        if (input.damaged) {
            at_DiscardLine(&parser);
        }
    }
    while (input_offset < input.length) {
        const char *response = at_Feed(&parser, input.data[input_offset]);
        input_offset++;
        if (response != NULL) {
            if (input_offset < input.length) {
                at_control_Event(BOARD_IO_EVENT_RX_AVAILABLE);
            }
            return response;
        }
    }
    return NULL;
}

osStatus_t at_control_Init(void)
{
    const osThreadAttr_t attributes = {
        .name = "AT_CONTROL",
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
    rx.dma_buffer = rx_dma_buffer;
    rx.timeout_bits = 116U;
    rx.queue = rx_queue;
    osStatus_t status = board_io_RegisterTask(IO_CTRL, &port, &attributes, at_control_Task);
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

void at_control_Task(void *argument)
{
    (void)argument;
    uart_io_StartStream(&port);
    for (;;) {
        if (reply == NULL) {
            reply = at_control_next_reply();
        }
        if ((reply != NULL) &&
            (board_io_UartEnqueue(IO_CTRL, reply, (uint16_t)strlen(reply)) == IO_OK)) {
            reply = NULL;
        }
        (void)task_io_WaitAndProcess(&port, 0U);
    }
}

void at_control_Event(board_io_event_t event)
{
    task_io_PostEvent(&port, event);
}
