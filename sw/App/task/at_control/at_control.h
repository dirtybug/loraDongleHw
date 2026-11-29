#ifndef AT_CONTROL_H
#define AT_CONTROL_H

#include "board_io.h"

osStatus_t at_control_Init(void);
void at_control_Task(void *argument);
void at_control_Event(board_io_event_t event);

#endif
