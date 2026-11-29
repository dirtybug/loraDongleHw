#include "radio_433.h"
#include "../task_io.h"
#include "debug_uart.h"
#include <string.h>

#define RADIO433_AIR_TX_QUEUE_DEPTH 4U

static osMessageQueueId_t req_queue;
static osMessageQueueId_t air_tx_queue;

static board_io_task_t port = {
    .event = radio_433_Event,
    .spi = SPI1,
    .select_port = A_NSS_GPIO_Port,   .select_pin = A_NSS_Pin,
    .power_port  = RF433_EN_GPIO_Port,.power_pin  = RF433_EN_Pin,
    .busy_port   = A_BUSY_GPIO_Port,  .busy_pin   = A_BUSY_Pin,
    .reset_port  = A_RESET_GPIO_Port, .reset_pin  = A_RESET_Pin,
    .rxen_port   = A_RXEN_GPIO_Port,  .rxen_pin   = A_RXEN_Pin,
    .txen_port   = A_TXEN_GPIO_Port,  .txen_pin   = A_TXEN_Pin,
    .sck_port    = A_SCK_GPIO_Port,   .sck_pin    = A_SCK_Pin,
    .miso_port   = A_MISO_GPIO_Port,  .miso_pin   = A_MISO_Pin,
    .mosi_port   = A_MOSI_GPIO_Port,  .mosi_pin   = A_MOSI_Pin,
    .spi_af      = LL_GPIO_AF_0,
    .rx = { DMA1, 1U },
    .tx = { DMA1, 2U }
};

board_io_status_t radio_433_Send(const uint8_t *data, uint8_t length)
{
    if ((data == NULL) || (length == 0U) || (length > RADIO_MAX_PAYLOAD)) {
        return IO_INVALID;
    }
    if (air_tx_queue == NULL) {
        return IO_NOT_READY;
    }
    radio_packet_t pkt = { .length = length, .rssi_dbm = 0, .snr_db = 0 };
    (void)memcpy(pkt.data, data, length);
    if (osMessageQueuePut(air_tx_queue, &pkt, 0U, 0U) != osOK) {
        return IO_QUEUE_FULL;
    }
    radio_433_Event(BOARD_IO_EVENT_AIR_TX);
    return IO_OK;
}

osStatus_t radio_433_Init(void)
{
    const osThreadAttr_t attributes = {
        .name = "RADIO_433",
        .stack_size = 1280U
    };
    req_queue = osMessageQueueNew(BOARD_SPI_REQ_QUEUE_DEPTH, sizeof(board_io_request_t *), NULL);
    if (req_queue == NULL) {
        return osErrorNoMemory;
    }
    air_tx_queue = osMessageQueueNew(RADIO433_AIR_TX_QUEUE_DEPTH, sizeof(radio_packet_t), NULL);
    if (air_tx_queue == NULL) {
        (void)osMessageQueueDelete(req_queue);
        req_queue = NULL;
        return osErrorNoMemory;
    }
    port.queue = req_queue;
    osStatus_t status = board_io_RegisterTask(IO_SPI433, &port, &attributes, radio_433_Task);
    if (status != osOK) {
        (void)osMessageQueueDelete(air_tx_queue);
        (void)osMessageQueueDelete(req_queue);
        air_tx_queue = NULL;
        req_queue = NULL;
        port.queue = NULL;
    }
    return status;
}

void radio_433_Task(void *argument)
{
    (void)argument;
    static radio_packet_t rx_pkt;
    static radio_packet_t tx_pkt;
    const uint32_t extra = (uint32_t)BOARD_IO_EVENT_RADIO_IRQ | (uint32_t)BOARD_IO_EVENT_AIR_TX;

    for (;;) {
        uint32_t flags = task_io_WaitAndProcess(&port, extra);

        if ((flags & (uint32_t)BOARD_IO_EVENT_RADIO_IRQ) != 0U) {
            bool rx_ready = false;
            if ((radio_lora_ProcessIrq(RADIO_433, &rx_pkt, &rx_ready) == IO_OK) && rx_ready) {
                (void)board_io_UartEnqueue(IO_DATA433, rx_pkt.data, rx_pkt.length);
                radio_mesh_route_t mr = radio_lora_GetMeshRoute();
                if ((mr == MESH_ROUTE_433) || (mr == MESH_ROUTE_DUAL)) {
                    (void)board_io_UartEnqueue(IO_MESH, rx_pkt.data, rx_pkt.length);
                }
                (void)debug_uart_Printf("433 RX %uB RSSI=%d SNR=%d\r\n",
                                        (unsigned int)rx_pkt.length,
                                        (int)rx_pkt.rssi_dbm,
                                        (int)rx_pkt.snr_db);
            }
        }

        if (osMessageQueueGet(air_tx_queue, &tx_pkt, NULL, 0U) == osOK) {
            if (radio_lora_StartTx(RADIO_433, tx_pkt.data, tx_pkt.length) != IO_OK) {
                (void)debug_uart_Printf("433 TX skipped (radio off/busy)\r\n");
            }
        }
    }
}

void radio_433_Event(board_io_event_t event)
{
    task_io_PostEvent(&port, event);
}
