#include "uart_io.h"
#include "dma_io.h"

static void uart_io_publish_rx(const board_io_task_t *port, uint16_t length, bool damaged)
{
    uart_rx_stream_t *stream = port->rx_stream;
    if ((length == 0U) && (!damaged) && (!stream->overrun)) {
        return;
    }
    stream->message.length = length;
    stream->message.damaged = damaged || stream->overrun;
    if (osMessageQueuePut(stream->queue, &stream->message, 0U, 0U) == osOK) {
        stream->overrun = false;
        port->event(BOARD_IO_EVENT_RX_AVAILABLE);
    } else {
        stream->overrun = true;
    }
}

void uart_io_RxDmaProgress(const board_io_task_t *port)
{
    uart_rx_stream_t *stream = port->rx_stream;
    uint32_t end = dma_io_RxPosition(port->rx, stream->wraps, UART_RX_DMA_CAPACITY);
    if ((end - stream->cursor) > UART_RX_MAX) {
        stream->damaged = true;
    }
}

static void uart_io_publish_dma(const board_io_task_t *port)
{
    uart_rx_stream_t *stream = port->rx_stream;
    uint32_t end = dma_io_RxPosition(port->rx, stream->wraps, UART_RX_DMA_CAPACITY);
    uint32_t length = end - stream->cursor;
    bool damaged = stream->damaged || (length > UART_RX_MAX);
    if (!damaged) {
        for (uint32_t i = 0U; i < length; ++i) {
            stream->message.data[i] =
                stream->dma_buffer[(stream->cursor + i) % UART_RX_DMA_CAPACITY];
        }
        uint32_t latest = dma_io_RxPosition(port->rx, stream->wraps, UART_RX_DMA_CAPACITY);
        damaged = ((latest - stream->cursor) > UART_RX_DMA_CAPACITY);
    }
    stream->cursor = end;
    stream->damaged = false;
    uart_io_publish_rx(port, damaged ? 0U : (uint16_t)length, damaged);
}

static void uart_io_stream_irq(const board_io_task_t *port, uint32_t status)
{
    USART_TypeDef *uart = port->uart;
    uart_rx_stream_t *stream = port->rx_stream;
    if ((status & (USART_ISR_ORE | USART_ISR_NE | USART_ISR_FE | USART_ISR_PE)) != 0U) {
        uart->ICR = USART_ICR_ORECF | USART_ICR_NECF | USART_ICR_FECF | USART_ICR_PECF;
        stream->damaged = true;
    }

    uint32_t boundary = (stream->timeout_bits != 0U) ? USART_ISR_RTOF : USART_ISR_IDLE;
    if ((stream->dma_buffer == NULL) && ((status & USART_ISR_RXNE_RXFNE) != 0U)) {
        uint8_t byte = (uint8_t)uart->RDR;
        if (stream->cursor < UART_RX_MAX) {
            stream->message.data[stream->cursor] = byte;
            stream->cursor++;
        } else {
            stream->damaged = true;
        }
    }
    if ((status & boundary) == 0U) {
        return;
    }

    uart->ICR = (stream->timeout_bits != 0U) ? USART_ICR_RTOCF : USART_ICR_IDLECF;
    if (stream->dma_buffer != NULL) {
        uart_io_publish_dma(port);
    } else {
        uart_io_publish_rx(port, stream->damaged ? 0U : (uint16_t)stream->cursor,
                           stream->damaged);
        stream->cursor = 0U;
        stream->damaged = false;
    }
}

static void uart_io_arm_rx_dma(const board_io_task_t *port)
{
    uart_rx_stream_t *stream = port->rx_stream;
    stream->cursor = 0U;
    stream->wraps = 0U;
    dma_io_Start(port->rx, (uintptr_t)&port->uart->RDR, stream->dma_buffer,
                 UART_RX_DMA_CAPACITY);
    SET_BIT(port->uart->CR3, USART_CR3_DMAR);
}

void uart_io_RxDmaError(board_io_task_t *port)
{
    port->rx_stream->damaged = true;
    uart_io_arm_rx_dma(port);
}

void uart_io_StartStream(board_io_task_t *port)
{
    USART_TypeDef *uart = port->uart;
    const uart_rx_stream_t *stream = port->rx_stream;
    uart->ICR = USART_ICR_IDLECF | USART_ICR_ORECF | USART_ICR_NECF |
                USART_ICR_FECF | USART_ICR_PECF;
    if (stream->dma_buffer != NULL) {
        uart_io_arm_rx_dma(port);
    } else {
        SET_BIT(uart->CR1, USART_CR1_RXNEIE_RXFNEIE);
    }
    if (stream->timeout_bits != 0U) {
        LL_USART_SetRxTimeout(uart, stream->timeout_bits);
        LL_USART_ClearFlag_RTO(uart);
        LL_USART_EnableRxTimeout(uart);
        LL_USART_EnableIT_RTO(uart);
    } else {
        SET_BIT(uart->CR1, USART_CR1_IDLEIE);
    }
    SET_BIT(uart->CR3, USART_CR3_EIE);
}

void uart_io_Irq(board_io_task_t *port)
{
    USART_TypeDef *uart = port->uart;
    board_io_request_t *request = port->active;
    uint32_t status = uart->ISR;

    if ((port->rx_stream != NULL) &&
        ((uart->CR1 & (USART_CR1_RTOIE | USART_CR1_IDLEIE)) != 0U)) {
        uart_io_stream_irq(port, status);
    }
    if (request == NULL) {
        return;
    }
    if ((port->rx_stream == NULL) && ((uart->CR3 & USART_CR3_EIE) != 0U) &&
        ((status & (USART_ISR_ORE | USART_ISR_NE | USART_ISR_FE | USART_ISR_PE)) != 0U)) {
        uart->ICR = USART_ICR_ORECF | USART_ICR_NECF | USART_ICR_FECF | USART_ICR_PECF;
        CLEAR_BIT(uart->CR1, USART_CR1_RXNEIE_RXFNEIE | USART_CR1_TXEIE_TXFNFIE | USART_CR1_TCIE);
        CLEAR_BIT(uart->CR3, USART_CR3_EIE | USART_CR3_DMAR | USART_CR3_DMAT);
        port->event(BOARD_IO_EVENT_ERROR);
        return;
    }
    if ((port->rx_stream == NULL) && ((status & USART_ISR_RXNE_RXFNE) != 0U) &&
        ((uart->CR1 & USART_CR1_RXNEIE_RXFNEIE) != 0U)) {
        request->rx[port->rx_pos] = (uint8_t)uart->RDR;
        port->rx_pos++;
        if (port->rx_pos == request->length) {
            CLEAR_BIT(uart->CR1, USART_CR1_RXNEIE_RXFNEIE | USART_CR1_PEIE);
            CLEAR_BIT(uart->CR3, USART_CR3_EIE);
            port->event(BOARD_IO_EVENT_RX_END);
        }
    }
    if (((status & USART_ISR_TXE_TXFNF) != 0U) &&
        ((uart->CR1 & USART_CR1_TXEIE_TXFNFIE) != 0U)) {
        uart->TDR = request->tx[port->tx_pos];
        port->tx_pos++;
        if (port->tx_pos == request->length) {
            CLEAR_BIT(uart->CR1, USART_CR1_TXEIE_TXFNFIE);
            SET_BIT(uart->CR1, USART_CR1_TCIE);
        }
    }
    if (((uart->CR1 & USART_CR1_TCIE) != 0U) && ((uart->ISR & USART_ISR_TC) != 0U)) {
        CLEAR_BIT(uart->CR1, USART_CR1_TCIE);
        uart->ICR = USART_ICR_TCCF;
        port->event(BOARD_IO_EVENT_TX_END);
    }
}

void uart_io_Start(board_io_task_t *port, const board_io_request_t *request)
{
    USART_TypeDef *uart = port->uart;
    if (request->rx != NULL) {
        uart->ICR = USART_ICR_ORECF | USART_ICR_NECF | USART_ICR_FECF | USART_ICR_PECF;
        SET_BIT(uart->CR3, USART_CR3_EIE);
        if (port->rx.unit != NULL) {
            dma_io_Start(port->rx, (uintptr_t)&uart->RDR, request->rx, request->length);
            SET_BIT(uart->CR3, USART_CR3_DMAR);
        } else {
            SET_BIT(uart->CR1, USART_CR1_RXNEIE_RXFNEIE);
        }
    }
    if (request->tx != NULL) {
        uart->ICR = USART_ICR_TCCF;
        if (port->tx.unit != NULL) {
            dma_io_Start(port->tx, (uintptr_t)&uart->TDR, request->tx, request->length);
            SET_BIT(uart->CR3, USART_CR3_DMAT);
        } else {
            SET_BIT(uart->CR1, USART_CR1_TXEIE_TXFNFIE);
        }
    }
}

void uart_io_Stop(const board_io_task_t *port)
{
    CLEAR_BIT(port->uart->CR1, USART_CR1_TXEIE_TXFNFIE | USART_CR1_TCIE);
    CLEAR_BIT(port->uart->CR3, USART_CR3_DMAT);
    if (port->rx_stream == NULL) {
        CLEAR_BIT(port->uart->CR3, USART_CR3_DMAR);
        CLEAR_BIT(port->uart->CR1, USART_CR1_RXNEIE_RXFNEIE);
        CLEAR_BIT(port->uart->CR3, USART_CR3_EIE);
    }
}

void uart_io_DmaComplete(const board_io_task_t *port, board_io_event_t event)
{
    if (event == BOARD_IO_EVENT_TX_END) {
        CLEAR_BIT(port->uart->CR3, USART_CR3_DMAT);
        SET_BIT(port->uart->CR1, USART_CR1_TCIE);
    } else {
        CLEAR_BIT(port->uart->CR3, USART_CR3_DMAR | USART_CR3_EIE);
        port->event(event);
    }
}
