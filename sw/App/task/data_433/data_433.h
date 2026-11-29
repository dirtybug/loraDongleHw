#ifndef DATA_433_H
#define DATA_433_H

#include "../../drivers/uart_io.h"

osStatus_t data_433_Init(void);
void data_433_Task(void *argument);
void data_433_Event(board_io_event_t event);

/* Called in task context for each RX message. Override in the application. */
void data_433_OnRx(const uart_rx_message_t *message);

#endif
