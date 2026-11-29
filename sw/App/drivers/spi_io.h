#ifndef SPI_IO_H
#define SPI_IO_H

#include "../task/board_io_task.h"

void spi_io_Init(const board_io_task_t *port);
void spi_io_BusyIrq(const board_io_task_t *port);
void spi_io_Start(const board_io_task_t *port, const board_io_request_t *request);
void spi_io_Stop(const board_io_task_t *port);
board_io_status_t spi_io_SetPower(const board_io_task_t *port, bool enable);
board_io_status_t spi_io_SetRfSwitch(const board_io_task_t *port, board_rf_switch_t mode);
board_io_status_t spi_io_Prepare(const board_io_task_t *port, uint32_t start, uint32_t timeout);
board_io_status_t spi_io_WaitReadyAfterFrame(const board_io_task_t *port, uint32_t start,
                                             uint32_t timeout);

#endif
