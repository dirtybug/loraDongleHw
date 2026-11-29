#ifndef UART_IO_H
#define UART_IO_H

#include "../task/board_io_task.h"

#define UART_RX_MAX          128U
#define UART_RX_DMA_CAPACITY 256U
#define UART_RX_QUEUE_DEPTH  4U

typedef struct {
    uint16_t length;
    bool damaged;
    uint8_t data[UART_RX_MAX];
} uart_rx_message_t;

struct uart_rx_stream_s {
    osMessageQueueId_t queue;
    uint8_t *dma_buffer;
    uint32_t wraps;
    uint32_t cursor;
    uint16_t timeout_bits;
    bool damaged;
    bool overrun;
    uart_rx_message_t message;
};

void uart_io_Start(board_io_task_t *port, const board_io_request_t *request);
void uart_io_Stop(const board_io_task_t *port);
void uart_io_Irq(board_io_task_t *port);
void uart_io_StartStream(board_io_task_t *port);
void uart_io_RxDmaProgress(const board_io_task_t *port);
void uart_io_RxDmaError(board_io_task_t *port);
void uart_io_DmaComplete(const board_io_task_t *port, board_io_event_t event);

#endif
