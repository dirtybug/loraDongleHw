#ifndef TASK_IO_H
#define TASK_IO_H

#include "board_io_task.h"

/* Processes up to one queued request or blocks waiting for events.
 * Returns the thread flags that woke the task (or 0U if a request was processed). */
uint32_t task_io_WaitAndProcess(board_io_task_t *port, uint32_t extra_flags);
void task_io_PostEvent(const board_io_task_t *port, board_io_event_t event);

osStatus_t task_io_Create(board_io_task_t *port, const osThreadAttr_t *attributes,
                          osThreadFunc_t entry);
board_io_status_t task_io_Transfer(board_io_task_t *port, const uint8_t *tx, uint8_t *rx,
                                   uint16_t length, uint32_t timeout);
board_io_status_t task_io_UartEnqueue(board_io_task_t *port, const void *data, uint16_t length);
board_io_status_t task_io_RadioPower(board_io_task_t *port, bool enable);
board_io_status_t task_io_RadioSetRfSwitch(board_io_task_t *port, board_rf_switch_t mode);

#endif
