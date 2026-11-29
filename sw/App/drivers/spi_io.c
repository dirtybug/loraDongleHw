#include "spi_io.h"
#include "dma_io.h"

static void spi_io_set_pin_analog(GPIO_TypeDef *gpio, uint32_t pin)
{
    if (gpio != NULL) {
        LL_GPIO_SetPinPull(gpio, pin, LL_GPIO_PULL_NO);
        LL_GPIO_SetPinMode(gpio, pin, LL_GPIO_MODE_ANALOG);
    }
}

static void spi_io_set_pin_output(GPIO_TypeDef *gpio, uint32_t pin, uint32_t speed)
{
    if (gpio != NULL) {
        LL_GPIO_SetPinOutputType(gpio, pin, LL_GPIO_OUTPUT_PUSHPULL);
        LL_GPIO_SetPinSpeed(gpio, pin, speed);
        LL_GPIO_SetPinPull(gpio, pin, LL_GPIO_PULL_NO);
        LL_GPIO_SetPinMode(gpio, pin, LL_GPIO_MODE_OUTPUT);
    }
}

static void spi_io_set_pin_af(GPIO_TypeDef *gpio, uint32_t pin, uint32_t af)
{
    if (gpio != NULL) {
        LL_GPIO_SetPinOutputType(gpio, pin, LL_GPIO_OUTPUT_PUSHPULL);
        LL_GPIO_SetPinSpeed(gpio, pin, LL_GPIO_SPEED_FREQ_HIGH);
        LL_GPIO_SetPinPull(gpio, pin, LL_GPIO_PULL_NO);
        if (pin <= LL_GPIO_PIN_7) {
            LL_GPIO_SetAFPin_0_7(gpio, pin, af);
        } else {
            LL_GPIO_SetAFPin_8_15(gpio, pin, af);
        }
        LL_GPIO_SetPinMode(gpio, pin, LL_GPIO_MODE_ALTERNATE);
    }
}

/* Put all radio signal pins in Hi-Z to prevent back-powering when rail is OFF. */
static void spi_io_isolate_pins(const board_io_task_t *port)
{
    LL_SPI_Disable(port->spi);
    LL_GPIO_ResetOutputPin(port->reset_port, port->reset_pin);
    LL_GPIO_ResetOutputPin(port->select_port, port->select_pin);
    if (port->rxen_port != NULL) {
        LL_GPIO_ResetOutputPin(port->rxen_port, port->rxen_pin);
    }
    if (port->txen_port != NULL) {
        LL_GPIO_ResetOutputPin(port->txen_port, port->txen_pin);
    }
    spi_io_set_pin_analog(port->sck_port, port->sck_pin);
    spi_io_set_pin_analog(port->miso_port, port->miso_pin);
    spi_io_set_pin_analog(port->mosi_port, port->mosi_pin);
    spi_io_set_pin_analog(port->select_port, port->select_pin);
    spi_io_set_pin_analog(port->reset_port, port->reset_pin);
    spi_io_set_pin_analog(port->rxen_port, port->rxen_pin);
    spi_io_set_pin_analog(port->txen_port, port->txen_pin);
}

static void spi_io_restore_pins(const board_io_task_t *port)
{
    LL_GPIO_SetOutputPin(port->select_port, port->select_pin);
    LL_GPIO_ResetOutputPin(port->reset_port, port->reset_pin);
    if (port->rxen_port != NULL) {
        LL_GPIO_ResetOutputPin(port->rxen_port, port->rxen_pin);
    }
    if (port->txen_port != NULL) {
        LL_GPIO_ResetOutputPin(port->txen_port, port->txen_pin);
    }
    spi_io_set_pin_af(port->sck_port, port->sck_pin, port->spi_af);
    spi_io_set_pin_af(port->miso_port, port->miso_pin, port->spi_af);
    spi_io_set_pin_af(port->mosi_port, port->mosi_pin, port->spi_af);
    spi_io_set_pin_output(port->select_port, port->select_pin, LL_GPIO_SPEED_FREQ_HIGH);
    spi_io_set_pin_output(port->reset_port, port->reset_pin, LL_GPIO_SPEED_FREQ_LOW);
    spi_io_set_pin_output(port->rxen_port, port->rxen_pin, LL_GPIO_SPEED_FREQ_LOW);
    spi_io_set_pin_output(port->txen_port, port->txen_pin, LL_GPIO_SPEED_FREQ_LOW);
}

void spi_io_Start(const board_io_task_t *port, const board_io_request_t *request)
{
    SPI_TypeDef *spi = port->spi;
    LL_SPI_SetRxFIFOThreshold(spi, LL_SPI_RX_FIFO_TH_QUARTER);
    LL_GPIO_ResetOutputPin(port->select_port, port->select_pin);
    dma_io_Start(port->rx, (uintptr_t)&spi->DR, request->rx, request->length);
    dma_io_Start(port->tx, (uintptr_t)&spi->DR, request->tx, request->length);
    SET_BIT(spi->CR2, SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN);
    LL_SPI_Enable(spi);
}

static board_io_status_t spi_io_wait_radio_ready(const board_io_task_t *port, uint32_t start,
                                                 uint32_t timeout)
{
    (void)osThreadFlagsClear(BOARD_IO_EVENT_RADIO_READY);
    for (;;) {
        uint32_t elapsed = osKernelGetTickCount() - start;
        if (elapsed >= timeout) {
            return IO_TIMEOUT;
        }
        if (LL_GPIO_IsInputPinSet(port->busy_port, port->busy_pin) == 0U) {
            return IO_OK;
        }
        uint32_t flags = osThreadFlagsWait(BOARD_IO_EVENT_RADIO_READY, osFlagsWaitAny,
                                           timeout - elapsed);
        if ((flags == osFlagsErrorTimeout) || (flags == osFlagsErrorResource)) {
            return IO_TIMEOUT;
        }
        if ((flags & osFlagsError) != 0U) {
            return IO_HARDWARE_ERROR;
        }
    }
}

board_io_status_t spi_io_SetRfSwitch(const board_io_task_t *port, board_rf_switch_t mode)
{
    if (LL_GPIO_IsOutputPinSet(port->power_port, port->power_pin) == 0U) {
        return IO_NOT_READY;
    }
    if ((port->rxen_port == NULL) || (port->txen_port == NULL)) {
        return IO_INVALID;
    }
    switch (mode) {
    case RF_SWITCH_RX:
        LL_GPIO_ResetOutputPin(port->txen_port, port->txen_pin);
        LL_GPIO_SetOutputPin(port->rxen_port, port->rxen_pin);
        break;
    case RF_SWITCH_TX:
        LL_GPIO_ResetOutputPin(port->rxen_port, port->rxen_pin);
        LL_GPIO_SetOutputPin(port->txen_port, port->txen_pin);
        break;
    case RF_SWITCH_OFF:
    default:
        LL_GPIO_ResetOutputPin(port->rxen_port, port->rxen_pin);
        LL_GPIO_ResetOutputPin(port->txen_port, port->txen_pin);
        break;
    }
    return IO_OK;
}

board_io_status_t spi_io_SetPower(const board_io_task_t *port, bool enable)
{
    if (!enable) {
        spi_io_isolate_pins(port);
        LL_GPIO_ResetOutputPin(port->power_port, port->power_pin);
        return IO_OK;
    }

    spi_io_isolate_pins(port);
    LL_GPIO_SetOutputPin(port->power_port, port->power_pin);
    (void)osDelay(10U);
    spi_io_restore_pins(port);
    (void)osDelay(2U);
    LL_GPIO_SetOutputPin(port->reset_port, port->reset_pin);
    (void)osDelay(10U);
    board_io_status_t result = spi_io_wait_radio_ready(port, osKernelGetTickCount(), 100U);
    if (result != IO_OK) {
        spi_io_isolate_pins(port);
        LL_GPIO_ResetOutputPin(port->power_port, port->power_pin);
    }
    return result;
}

void spi_io_Init(const board_io_task_t *port)
{
    spi_io_isolate_pins(port);
    LL_GPIO_ResetOutputPin(port->power_port, port->power_pin);

    /* Radio BUSY pins are PC4 and PD8, on the existing EXTI4_15 vector. */
    if (port->busy_port == GPIOC) {
        LL_EXTI_SetEXTISource(LL_EXTI_CONFIG_PORTC, LL_EXTI_CONFIG_LINE4);
    } else {
        LL_EXTI_SetEXTISource(LL_EXTI_CONFIG_PORTD, LL_EXTI_CONFIG_LINE8);
    }
    LL_EXTI_ClearFallingFlag_0_31(port->busy_pin);
    LL_EXTI_EnableFallingTrig_0_31(port->busy_pin);
    LL_EXTI_EnableIT_0_31(port->busy_pin);
}

void spi_io_BusyIrq(const board_io_task_t *port)
{
    if (LL_EXTI_IsActiveFallingFlag_0_31(port->busy_pin) != 0U) {
        LL_EXTI_ClearFallingFlag_0_31(port->busy_pin);
        port->event(BOARD_IO_EVENT_RADIO_READY);
    }
}

void spi_io_Stop(const board_io_task_t *port)
{
    CLEAR_BIT(port->spi->CR2, SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN);
    LL_SPI_Disable(port->spi);
    if (LL_GPIO_IsOutputPinSet(port->power_port, port->power_pin) != 0U) {
        LL_GPIO_SetOutputPin(port->select_port, port->select_pin);
    }
    for (uint32_t i = 0U; (i < 4U) && (LL_SPI_IsActiveFlag_RXNE(port->spi) != 0U); ++i) {
        (void)LL_SPI_ReceiveData8(port->spi);
    }
    LL_SPI_ClearFlag_OVR(port->spi);
}

board_io_status_t spi_io_Prepare(const board_io_task_t *port, uint32_t start, uint32_t timeout)
{
    if (LL_GPIO_IsOutputPinSet(port->power_port, port->power_pin) == 0U) {
        return IO_NOT_READY;
    }
    return spi_io_wait_radio_ready(port, start, timeout);
}

board_io_status_t spi_io_WaitReadyAfterFrame(const board_io_task_t *port, uint32_t start,
                                             uint32_t timeout)
{
    /* SX126x BUSY rises within <= 600 ns after NSS rising edge (~64 CPU cycles at 64 MHz). */
    for (uint32_t i = 0U; i < 64U; ++i) {
        __NOP();
    }
    return spi_io_wait_radio_ready(port, start, timeout);
}
