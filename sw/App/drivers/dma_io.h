#ifndef DMA_IO_H
#define DMA_IO_H

#include "../task/board_io_task.h"

void dma_io_Start(dma_channel_t dma, uintptr_t peripheral, const void *buffer, uint16_t size);
void dma_io_Stop(dma_channel_t dma);
uint32_t dma_io_RxPosition(dma_channel_t dma, uint32_t wraps, uint16_t capacity);
void dma_io_Irq(board_io_task_t *port);

#endif
