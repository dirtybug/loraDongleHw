#ifndef BOARD_IO_H
#define BOARD_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cmsis_os2.h"

typedef enum {
    IO_CTRL = 0,
    IO_DATA433,
    IO_DATA868,
    IO_MESH,
    IO_LOG,
    IO_SPI433,
    IO_SPI868,
    IO_PORT_COUNT
} board_io_port_t;

typedef enum {
    IO_OK = 0,
    IO_INVALID,
    IO_NOT_READY,
    IO_TIMEOUT,
    IO_HARDWARE_ERROR,
    IO_QUEUE_FULL,
    IO_BUSY
} board_io_status_t;

/* UART TX_END signals the last stop bit. SPI is full duplex: TX_END
 * signals DMA has fed the TX FIFO; RX_END signals reception of the final
 * byte. RADIO_IRQ signals SX126x DIO1 rising edge. */
typedef enum {
    BOARD_IO_EVENT_RX_END       = 1U << 0,
    BOARD_IO_EVENT_TX_END       = 1U << 1,
    BOARD_IO_EVENT_ERROR        = 1U << 2,
    BOARD_IO_EVENT_QUEUE_READY  = 1U << 3,
    BOARD_IO_EVENT_RX_AVAILABLE = 1U << 4,
    BOARD_IO_EVENT_RADIO_READY  = 1U << 5,
    BOARD_IO_EVENT_RADIO_IRQ    = 1U << 6,
    BOARD_IO_EVENT_AIR_TX       = 1U << 7
} board_io_event_t;

typedef enum {
    RF_SWITCH_OFF = 0,
    RF_SWITCH_RX,
    RF_SWITCH_TX
} board_rf_switch_t;

#define BOARD_UART_MAX_MESSAGE 128U

osStatus_t board_io_Init(void);

board_io_status_t board_io_Transfer(board_io_port_t port, const uint8_t *tx,
                                    uint8_t *rx, uint16_t length,
                                    uint32_t timeout);

board_io_status_t board_io_UartEnqueue(board_io_port_t port, const void *data,
                                       uint16_t length);

board_io_status_t board_io_RadioPower(board_io_port_t port, bool enable);
board_io_status_t board_io_RadioSetRfSwitch(board_io_port_t port,
                                            board_rf_switch_t mode);
bool board_io_RadioIsPowered(board_io_port_t port);

void board_io_SetLed(bool on);
bool board_io_GetLed(void);
bool board_io_IsUsbSuspended(void);
bool board_io_IsUsbPowerEnabled(void);

void board_io_RadioBusyIrq(void);
void board_io_RadioDioIrq(board_io_port_t port);
void board_io_DmaIrq(void);
void board_io_UartIrq(void);

#endif
