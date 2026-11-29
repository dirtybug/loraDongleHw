#include "task_io.h"
#include "radio_spi.h"
#include "../drivers/dma_io.h"
#include "../drivers/spi_io.h"
#include "../drivers/uart_io.h"
#include "at_control/at_control.h"
#include "data_433/data_433.h"
#include "data_868/data_868.h"
#include "mesh/mesh.h"
#include "debug_log/debug_log.h"
#include "radio_433/radio_433.h"
#include "radio_868/radio_868.h"

static board_io_task_t *ports[IO_PORT_COUNT];

osStatus_t board_io_RegisterTask(board_io_port_t id, board_io_task_t *port,
                                 const osThreadAttr_t *attributes,
                                 osThreadFunc_t entry)
{
    osStatus_t status = task_io_Create(port, attributes, entry);
    if (status == osOK) {
        ports[id] = port;
    }
    return status;
}

osStatus_t board_io_Init(void)
{
    typedef osStatus_t (*board_init_fn_t)(void);
    static const board_init_fn_t init_table[] = {
        radio_spi_Init,
        at_control_Init,
        data_433_Init,
        data_868_Init,
        mesh_Init,
        debug_log_Init,
        radio_433_Init,
        radio_868_Init,
    };
    for (uint32_t i = 0U; i < (sizeof(init_table) / sizeof(init_table[0])); ++i) {
        osStatus_t status = init_table[i]();
        if (status != osOK) {
            return status;
        }
    }
    return osOK;
}

void board_io_RadioBusyIrq(void)
{
    for (uint32_t i = (uint32_t)IO_SPI433; i <= (uint32_t)IO_SPI868; ++i) {
        if (ports[i] != NULL) {
            spi_io_BusyIrq(ports[i]);
        }
    }
}

void board_io_RadioDioIrq(board_io_port_t port)
{
    if (((port == IO_SPI433) || (port == IO_SPI868)) && (ports[port] != NULL)) {
        ports[port]->event(BOARD_IO_EVENT_RADIO_IRQ);
    }
}

void board_io_DmaIrq(void)
{
    for (uint32_t i = 0U; i < (uint32_t)IO_PORT_COUNT; ++i) {
        if (ports[i] != NULL) {
            dma_io_Irq(ports[i]);
        }
    }
}

void board_io_UartIrq(void)
{
    for (uint32_t i = (uint32_t)IO_CTRL; i <= (uint32_t)IO_LOG; ++i) {
        if (ports[i] != NULL) {
            uart_io_Irq(ports[i]);
        }
    }
}

board_io_status_t board_io_Transfer(board_io_port_t id, const uint8_t *tx, uint8_t *rx,
                                    uint16_t length, uint32_t timeout)
{
    if (((uint32_t)id >= (uint32_t)IO_PORT_COUNT) || (length == 0U) ||
        (timeout == 0U) || (timeout == osWaitForever) ||
        ((tx == NULL) && (rx == NULL)) ||
        ((id >= IO_SPI433) && ((tx == NULL) || (rx == NULL)))) {
        return IO_INVALID;
    }
    return task_io_Transfer(ports[id], tx, rx, length, timeout);
}

board_io_status_t board_io_RadioPower(board_io_port_t id, bool enable)
{
    if ((id != IO_SPI433) && (id != IO_SPI868)) {
        return IO_INVALID;
    }
    return task_io_RadioPower(ports[id], enable);
}

board_io_status_t board_io_RadioSetRfSwitch(board_io_port_t id, board_rf_switch_t mode)
{
    if ((id != IO_SPI433) && (id != IO_SPI868)) {
        return IO_INVALID;
    }
    return task_io_RadioSetRfSwitch(ports[id], mode);
}

bool board_io_RadioIsPowered(board_io_port_t id)
{
    if (((id != IO_SPI433) && (id != IO_SPI868)) || (ports[id] == NULL)) {
        return false;
    }
    return LL_GPIO_IsOutputPinSet(ports[id]->power_port, ports[id]->power_pin) != 0U;
}

board_io_status_t board_io_UartEnqueue(board_io_port_t id, const void *data,
                                       uint16_t length)
{
    if (((uint32_t)id > (uint32_t)IO_LOG) || (data == NULL) ||
        (length == 0U) || (length > BOARD_UART_MAX_MESSAGE)) {
        return IO_INVALID;
    }
    return task_io_UartEnqueue(ports[id], data, length);
}

void board_io_SetLed(bool on)
{
    if (on) {
        LL_GPIO_SetOutputPin(MCU_LED_GPIO_Port, MCU_LED_Pin);
    } else {
        LL_GPIO_ResetOutputPin(MCU_LED_GPIO_Port, MCU_LED_Pin);
    }
}

bool board_io_GetLed(void)
{
    return LL_GPIO_IsOutputPinSet(MCU_LED_GPIO_Port, MCU_LED_Pin) != 0U;
}

bool board_io_IsUsbSuspended(void)
{
    return LL_GPIO_IsInputPinSet(USB_SUSP_GPIO_Port, USB_SUSP_Pin) != 0U;
}

bool board_io_IsUsbPowerEnabled(void)
{
    /* Active-low USB_PWREN_N from FT4232H: 0 = enumerated & powered. */
    return LL_GPIO_IsInputPinSet(USB_PWREN_N_GPIO_Port, USB_PWREN_N_Pin) == 0U;
}
