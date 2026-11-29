#ifndef DEBUG_LOG_H
#define DEBUG_LOG_H

#include "../../drivers/uart_io.h"

osStatus_t debug_log_Init(void);
void debug_log_Task(void *argument);
void debug_log_Event(board_io_event_t event);

/* Called in task context for each RX message. Override in the application. */
void debug_log_OnRx(const uart_rx_message_t *message);

#endif
