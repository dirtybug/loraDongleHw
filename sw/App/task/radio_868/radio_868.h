#ifndef RADIO_868_H
#define RADIO_868_H

#include "board_io.h"
#include "radio_spi.h"

osStatus_t radio_868_Init(void);
void radio_868_Task(void *argument);
void radio_868_Event(board_io_event_t event);
board_io_status_t radio_868_Send(const uint8_t *data, uint8_t length);

#endif
