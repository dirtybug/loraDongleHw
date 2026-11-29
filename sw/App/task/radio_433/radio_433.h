#ifndef RADIO_433_H
#define RADIO_433_H

#include "board_io.h"
#include "radio_spi.h"

osStatus_t radio_433_Init(void);
void radio_433_Task(void *argument);
void radio_433_Event(board_io_event_t event);
board_io_status_t radio_433_Send(const uint8_t *data, uint8_t length);

#endif
