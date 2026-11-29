#ifndef BOARD_IO_TASK_H
#define BOARD_IO_TASK_H

#include "board_io.h"
#include "main.h"

typedef struct board_io_request_s board_io_request_t;
typedef struct uart_rx_stream_s uart_rx_stream_t;

typedef enum {
    BOARD_OP_TRANSFER = 0,
    BOARD_OP_POWER_ON,
    BOARD_OP_POWER_OFF,
    BOARD_OP_RF_SWITCH
} board_io_op_t;

struct board_io_request_s {
    board_io_op_t operation;
    const uint8_t *tx;
    uint8_t *rx;
    uint16_t length;
    uint32_t timeout;
    board_rf_switch_t rf_switch;
    osSemaphoreId_t done;
    board_io_status_t result;
};

/* Message stored in each UART task's TX queue (owned by the UART task file). */
typedef struct {
    board_io_request_t *sync;
    uint16_t length;
    uint8_t data[BOARD_UART_MAX_MESSAGE];
} board_io_uart_msg_t;

#define BOARD_UART_TX_QUEUE_DEPTH 8U
#define BOARD_SPI_REQ_QUEUE_DEPTH 4U

typedef struct {
    DMA_TypeDef *unit;
    uint8_t channel;
} dma_channel_t;

typedef struct {
    void (*event)(board_io_event_t event);
    uart_rx_stream_t *rx_stream;
    USART_TypeDef *uart;
    SPI_TypeDef *spi;
    GPIO_TypeDef *select_port;
    uint32_t select_pin;
    GPIO_TypeDef *power_port;
    uint32_t power_pin;
    GPIO_TypeDef *busy_port;
    uint32_t busy_pin;
    GPIO_TypeDef *reset_port;
    uint32_t reset_pin;
    GPIO_TypeDef *rxen_port;
    uint32_t rxen_pin;
    GPIO_TypeDef *txen_port;
    uint32_t txen_pin;
    GPIO_TypeDef *sck_port;
    uint32_t sck_pin;
    GPIO_TypeDef *miso_port;
    uint32_t miso_pin;
    GPIO_TypeDef *mosi_port;
    uint32_t mosi_pin;
    uint32_t spi_af;
    dma_channel_t rx;
    dma_channel_t tx;
    osMessageQueueId_t queue;
    osThreadId_t thread;
    board_io_request_t *volatile active;
    uint16_t rx_pos;
    uint16_t tx_pos;
} board_io_task_t;

osStatus_t board_io_RegisterTask(board_io_port_t id, board_io_task_t *port,
                                 const osThreadAttr_t *attributes,
                                 osThreadFunc_t entry);

#endif
