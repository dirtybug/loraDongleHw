#include "dma_io.h"
#include "uart_io.h"

static uint32_t dma_io_shift(dma_channel_t dma)
{
    return 4U * ((uint32_t)dma.channel - 1U);
}

static DMA_Channel_TypeDef *dma_io_regs(dma_channel_t dma)
{
    return (DMA_Channel_TypeDef *)((uintptr_t)dma.unit + 8U +
                                   (20U * ((uintptr_t)dma.channel - 1U)));
}

void dma_io_Stop(dma_channel_t dma)
{
    if (dma.unit != NULL) {
        CLEAR_BIT(dma_io_regs(dma)->CCR, DMA_CCR_EN);
        dma.unit->IFCR = DMA_IFCR_CGIF1 << dma_io_shift(dma);
    }
}

void dma_io_Start(dma_channel_t dma, uintptr_t peripheral,
                  const void *buffer, uint16_t size)
{
    DMA_Channel_TypeDef *regs = dma_io_regs(dma);
    dma_io_Stop(dma);
    regs->CPAR = peripheral;
    regs->CMAR = (uintptr_t)buffer;
    regs->CNDTR = size;
    uint32_t interrupts = DMA_CCR_TCIE | DMA_CCR_TEIE;
    if ((regs->CCR & DMA_CCR_CIRC) != 0U) {
        interrupts |= DMA_CCR_HTIE;
    }
    SET_BIT(regs->CCR, interrupts | DMA_CCR_EN);
}

uint32_t dma_io_RxPosition(dma_channel_t dma, uint32_t wraps, uint16_t capacity)
{
    uint32_t tc = DMA_ISR_TCIF1 << dma_io_shift(dma);
    uint32_t before;
    uint32_t after;
    uint32_t remaining;
    do {
        before = dma.unit->ISR & tc;
        remaining = dma_io_regs(dma)->CNDTR;
        after = dma.unit->ISR & tc;
    } while (before != after);
    if (remaining == 0U) {
        return (wraps + 1U) * (uint32_t)capacity;
    }
    return ((wraps + ((after != 0U) ? 1U : 0U)) * (uint32_t)capacity) +
           ((uint32_t)capacity - remaining);
}

static void dma_io_event(board_io_task_t *port, dma_channel_t dma, board_io_event_t event)
{
    if (dma.unit == NULL) {
        return;
    }

    uint32_t flags = dma.unit->ISR >> dma_io_shift(dma);
    if ((port->rx_stream != NULL) && (event == BOARD_IO_EVENT_RX_END)) {
        if ((flags & DMA_ISR_TEIF1) != 0U) {
            dma_io_Stop(dma);
            uart_io_RxDmaError(port);
        } else if ((flags & (DMA_ISR_HTIF1 | DMA_ISR_TCIF1)) != 0U) {
            uint32_t clear = flags & (DMA_ISR_HTIF1 | DMA_ISR_TCIF1);
            /* Sample position while the wrap flag is still visible. */
            uart_io_RxDmaProgress(port);
            dma.unit->IFCR = clear << dma_io_shift(dma);
            if ((flags & DMA_ISR_TCIF1) != 0U) {
                ++port->rx_stream->wraps;
            }
        } else {
            /* No relevant circular RX DMA flag active. */
        }
        return;
    }
    if ((flags & (DMA_ISR_TCIF1 | DMA_ISR_TEIF1)) == 0U) {
        return;
    }
    dma_io_Stop(dma);

    if (port->active == NULL) {
        return;
    }
    if ((flags & DMA_ISR_TEIF1) != 0U) {
        port->event(BOARD_IO_EVENT_ERROR);
        return;
    }
    if (port->uart != NULL) {
        uart_io_DmaComplete(port, event);
    } else {
        port->event(event);
    }
}

void dma_io_Irq(board_io_task_t *port)
{
    dma_io_event(port, port->rx, BOARD_IO_EVENT_RX_END);
    dma_io_event(port, port->tx, BOARD_IO_EVENT_TX_END);
}
