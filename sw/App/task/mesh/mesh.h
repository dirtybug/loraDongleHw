#ifndef MESH_H
#define MESH_H

#include "../../drivers/uart_io.h"

osStatus_t mesh_Init(void);
void mesh_Task(void *argument);
void mesh_Event(board_io_event_t event);

/* Called in task context for each RX message. Override in the application. */
void mesh_OnRx(const uart_rx_message_t *message);

#endif
