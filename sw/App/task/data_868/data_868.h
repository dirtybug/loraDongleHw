#ifndef DATA_868_H
#define DATA_868_H

#include "../../drivers/uart_io.h"

osStatus_t data_868_Init(void);
void data_868_Task(void *argument);
void data_868_Event(board_io_event_t event);

/* Called in task context for each RX message. Override in the application. */
void data_868_OnRx(const uart_rx_message_t *message);

#endif
