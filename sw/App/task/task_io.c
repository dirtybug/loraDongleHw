#include "task_io.h"
#include "../drivers/dma_io.h"
#include "../drivers/spi_io.h"
#include "../drivers/uart_io.h"
#include <string.h>

#define TASK_IO_ALL_XFER_EVENTS \
    ((uint32_t)BOARD_IO_EVENT_RX_END | (uint32_t)BOARD_IO_EVENT_TX_END | \
     (uint32_t)BOARD_IO_EVENT_ERROR)

#define TASK_IO_UART_TX_TIMEOUT 1000U

void task_io_PostEvent(const board_io_task_t *port, board_io_event_t event)
{
    if ((port != NULL) && (port->thread != NULL)) {
        (void)osThreadFlagsSet(port->thread, (uint32_t)event);
    }
}

static board_io_status_t task_io_wait_transfer(const board_io_request_t *request,
                                               uint32_t start)
{
    uint32_t pending = ((request->rx != NULL) ? (uint32_t)BOARD_IO_EVENT_RX_END : 0U) |
                       ((request->tx != NULL) ? (uint32_t)BOARD_IO_EVENT_TX_END : 0U);
    while (pending != 0U) {
        uint32_t elapsed = osKernelGetTickCount() - start;
        uint32_t remaining = (elapsed < request->timeout) ? (request->timeout - elapsed) : 0U;
        uint32_t flags = osThreadFlagsWait(pending | (uint32_t)BOARD_IO_EVENT_ERROR,
                                           osFlagsWaitAny, remaining);
        if ((flags == osFlagsErrorTimeout) || (flags == osFlagsErrorResource)) {
            return IO_TIMEOUT;
        }
        if ((flags & (osFlagsError | (uint32_t)BOARD_IO_EVENT_ERROR)) != 0U) {
            return IO_HARDWARE_ERROR;
        }
        pending &= ~flags;
    }

    return ((osThreadFlagsGet() & (uint32_t)BOARD_IO_EVENT_ERROR) != 0U)
               ? IO_HARDWARE_ERROR : IO_OK;
}

static board_io_status_t task_io_transfer(board_io_task_t *port, board_io_request_t *request)
{
    const bool radio = (port->spi != NULL);
    uint32_t start = osKernelGetTickCount();
    if (radio) {
        board_io_status_t ready = spi_io_Prepare(port, start, request->timeout);
        if (ready != IO_OK) {
            return ready;
        }
    }

    (void)osThreadFlagsClear(TASK_IO_ALL_XFER_EVENTS);
    uint32_t irq = __get_PRIMASK();
    __disable_irq();
    port->rx_pos = 0U;
    port->tx_pos = 0U;
    port->active = request;
    if (radio) {
        spi_io_Start(port, request);
    } else {
        uart_io_Start(port, request);
    }
    __set_PRIMASK(irq);

    board_io_status_t result = task_io_wait_transfer(request, start);
    irq = __get_PRIMASK();
    __disable_irq();
    if (radio) {
        spi_io_Stop(port);
    } else {
        uart_io_Stop(port);
    }
    if (port->rx_stream == NULL) {
        dma_io_Stop(port->rx);
    }
    dma_io_Stop(port->tx);
    port->active = NULL;
    __set_PRIMASK(irq);

    if (radio && (result == IO_OK)) {
        result = spi_io_WaitReadyAfterFrame(port, start, request->timeout);
    }
    return result;
}

uint32_t task_io_WaitAndProcess(board_io_task_t *port, uint32_t extra_flags)
{
    board_io_uart_msg_t message;
    board_io_request_t *request = NULL;
    void *item = (port->uart != NULL) ? (void *)&message : (void *)&request;

    if (osMessageQueueGet(port->queue, item, NULL, 0U) != osOK) {
        if ((port->rx_stream != NULL) &&
            (osMessageQueueGetCount(port->rx_stream->queue) != 0U)) {
            return (uint32_t)BOARD_IO_EVENT_RX_AVAILABLE;
        }
        uint32_t wait_mask = (uint32_t)BOARD_IO_EVENT_QUEUE_READY |
                             TASK_IO_ALL_XFER_EVENTS |
                             (uint32_t)BOARD_IO_EVENT_RX_AVAILABLE |
                             extra_flags;
        uint32_t flags = osThreadFlagsWait(wait_mask, osFlagsWaitAny, osWaitForever);
        if ((flags & osFlagsError) != 0U) {
            return 0U;
        }
        return flags;
    }

    if (port->uart != NULL) {
        request = message.sync;
        if (request == NULL) {
            board_io_request_t queued = {
                .operation = BOARD_OP_TRANSFER,
                .tx = message.data,
                .rx = NULL,
                .length = message.length,
                .timeout = TASK_IO_UART_TX_TIMEOUT,
                .rf_switch = RF_SWITCH_OFF,
                .done = NULL,
                .result = IO_OK
            };
            (void)task_io_transfer(port, &queued);
            return 0U;
        }
    }

    if (request != NULL) {
        switch (request->operation) {
        case BOARD_OP_TRANSFER:
            request->result = task_io_transfer(port, request);
            break;
        case BOARD_OP_POWER_ON:
            request->result = spi_io_SetPower(port, true);
            break;
        case BOARD_OP_POWER_OFF:
            request->result = spi_io_SetPower(port, false);
            break;
        case BOARD_OP_RF_SWITCH:
            request->result = spi_io_SetRfSwitch(port, request->rf_switch);
            break;
        default:
            request->result = IO_INVALID;
            break;
        }
        (void)osSemaphoreRelease(request->done);
    }
    return 0U;
}

osStatus_t task_io_Create(board_io_task_t *port, const osThreadAttr_t *attributes,
                          osThreadFunc_t entry)
{
    if ((port == NULL) || (port->queue == NULL)) {
        return osErrorParameter;
    }
    if (port->spi != NULL) {
        spi_io_Init(port);
    }

    port->thread = osThreadNew(entry, NULL, attributes);
    if (port->thread == NULL) {
        return osErrorNoMemory;
    }
    return osOK;
}

static osStatus_t task_io_enqueue(const board_io_task_t *port, const void *item)
{
    osStatus_t status = osMessageQueuePut(port->queue, item, 0U, 0U);
    if (status == osOK) {
        (void)osThreadFlagsSet(port->thread, (uint32_t)BOARD_IO_EVENT_QUEUE_READY);
    }
    return status;
}

static board_io_status_t task_io_submit(board_io_task_t *port, board_io_request_t *request)
{
    if ((port == NULL) || (__get_IPSR() != 0U) || (__get_PRIMASK() != 0U) ||
        (osKernelGetState() != osKernelRunning)) {
        return IO_NOT_READY;
    }

    /* Direct execution if the task calls its own SPI/UART port to prevent self-deadlock! */
    if (osThreadGetId() == port->thread) {
        switch (request->operation) {
        case BOARD_OP_TRANSFER:
            return task_io_transfer(port, request);
        case BOARD_OP_POWER_ON:
            return spi_io_SetPower(port, true);
        case BOARD_OP_POWER_OFF:
            return spi_io_SetPower(port, false);
        case BOARD_OP_RF_SWITCH:
            return spi_io_SetRfSwitch(port, request->rf_switch);
        default:
            return IO_INVALID;
        }
    }

    request->done = osSemaphoreNew(1U, 0U, NULL);
    if (request->done == NULL) {
        return IO_NOT_READY;
    }
    board_io_status_t result = IO_NOT_READY;
    board_io_uart_msg_t message = { .sync = request };
    const void *item = (port->uart != NULL) ? (const void *)&message : (const void *)&request;
    if (task_io_enqueue(port, item) == osOK) {
        if (osSemaphoreAcquire(request->done, osWaitForever) == osOK) {
            result = request->result;
        }
    }
    (void)osSemaphoreDelete(request->done);
    return result;
}

board_io_status_t task_io_Transfer(board_io_task_t *port, const uint8_t *tx, uint8_t *rx,
                                   uint16_t length, uint32_t timeout)
{
    if ((rx != NULL) && (port != NULL) && (port->rx_stream != NULL)) {
        return IO_INVALID;
    }
    board_io_request_t request = {
        .operation = BOARD_OP_TRANSFER,
        .tx = tx,
        .rx = rx,
        .length = length,
        .timeout = timeout,
        .rf_switch = RF_SWITCH_OFF,
        .done = NULL,
        .result = IO_OK
    };
    return task_io_submit(port, &request);
}

board_io_status_t task_io_RadioPower(board_io_task_t *port, bool enable)
{
    board_io_request_t request = {
        .operation = enable ? BOARD_OP_POWER_ON : BOARD_OP_POWER_OFF,
        .tx = NULL,
        .rx = NULL,
        .length = 0U,
        .timeout = 0U,
        .rf_switch = RF_SWITCH_OFF,
        .done = NULL,
        .result = IO_OK
    };
    return task_io_submit(port, &request);
}

board_io_status_t task_io_RadioSetRfSwitch(board_io_task_t *port, board_rf_switch_t mode)
{
    board_io_request_t request = {
        .operation = BOARD_OP_RF_SWITCH,
        .tx = NULL,
        .rx = NULL,
        .length = 0U,
        .timeout = 0U,
        .rf_switch = mode,
        .done = NULL,
        .result = IO_OK
    };
    return task_io_submit(port, &request);
}

board_io_status_t task_io_UartEnqueue(board_io_task_t *port, const void *data,
                                      uint16_t length)
{
    if ((port == NULL) || (__get_IPSR() != 0U) || (__get_PRIMASK() != 0U) ||
        (osKernelGetState() != osKernelRunning)) {
        return IO_NOT_READY;
    }

    board_io_uart_msg_t message = { .sync = NULL, .length = length };
    (void)memcpy(message.data, data, length);
    osStatus_t status = task_io_enqueue(port, &message);
    if (status == osOK) {
        return IO_OK;
    }
    return (status == osErrorResource) ? IO_QUEUE_FULL : IO_NOT_READY;
}
