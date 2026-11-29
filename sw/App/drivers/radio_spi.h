#ifndef RADIO_SPI_H
#define RADIO_SPI_H

#include "board_io.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    RADIO_433 = 0,
    RADIO_868 = 1,
    RADIO_COUNT = 2
} radio_id_t;

typedef enum {
    RADIO_MODE_OFF = 0,
    RADIO_MODE_STBY,
    RADIO_MODE_RX,
    RADIO_MODE_TX
} radio_mode_t;

typedef enum {
    MESH_ROUTE_OFF = 0,
    MESH_ROUTE_433,
    MESH_ROUTE_868,
    MESH_ROUTE_DUAL
} radio_mesh_route_t;

typedef struct {
    uint8_t mode;
    uint8_t command;
} radio_chip_status_t;

typedef struct {
    uint32_t freq_hz;
    uint16_t bw_khz;
    uint16_t preamble_len;
    uint16_t sync_word;
    uint8_t sf;
    uint8_t cr;
    int8_t tx_power_dbm;
    bool crc_on;
    bool iq_invert;
} radio_lora_cfg_t;

typedef struct {
    bool powered;
    radio_mode_t mode;
    radio_lora_cfg_t cfg;
    int16_t last_rssi_dbm;
    int8_t last_snr_db;
    uint32_t tx_count;
    uint32_t rx_count;
    uint32_t crc_err_count;
    uint16_t last_irq;
} radio_state_t;

#define RADIO_MAX_PAYLOAD 128U

typedef struct {
    uint8_t length;
    int16_t rssi_dbm;
    int8_t snr_db;
    uint8_t data[RADIO_MAX_PAYLOAD];
} radio_packet_t;

/* SX126x IRQ bit definitions */
#define RADIO_IRQ_TX_DONE    0x0001U
#define RADIO_IRQ_RX_DONE    0x0002U
#define RADIO_IRQ_CRC_ERR    0x0040U
#define RADIO_IRQ_TIMEOUT    0x0200U
#define RADIO_IRQ_ALL_MASK   (RADIO_IRQ_TX_DONE | RADIO_IRQ_RX_DONE | \
                              RADIO_IRQ_CRC_ERR | RADIO_IRQ_TIMEOUT)

osStatus_t radio_spi_Init(void);

board_io_status_t radio_spi_SetPower(radio_id_t radio, bool enable);
board_io_status_t radio_spi_WriteCommand(radio_id_t radio, uint8_t opcode,
                                         const uint8_t *parameters, uint8_t length);
board_io_status_t radio_spi_ReadCommand(radio_id_t radio, uint8_t opcode,
                                        uint8_t *response, uint8_t length);
board_io_status_t radio_spi_GetStatus(radio_id_t radio, radio_chip_status_t *status);
board_io_status_t radio_spi_ReadRegisters(radio_id_t radio, uint16_t address,
                                          uint8_t *data, uint8_t length);
board_io_status_t radio_spi_WriteRegisters(radio_id_t radio, uint16_t address,
                                           const uint8_t *data, uint8_t length);
board_io_status_t radio_spi_ReadFifo(radio_id_t radio, uint8_t offset,
                                     uint8_t *data, uint8_t length);
board_io_status_t radio_spi_WriteFifo(radio_id_t radio, uint8_t offset,
                                      const uint8_t *data, uint8_t length);
board_io_status_t radio_spi_GetIrqStatus(radio_id_t radio, uint16_t *flags);
board_io_status_t radio_spi_ClearIrqStatus(radio_id_t radio, uint16_t flags);

/* High-level SX1262 / SX1268 LoRa + RF Coexistence API */
board_io_status_t radio_lora_Configure(radio_id_t radio);
board_io_status_t radio_lora_SetFrequency(radio_id_t radio, uint32_t freq_hz);
board_io_status_t radio_lora_SetModulation(radio_id_t radio, uint8_t sf,
                                           uint16_t bw_khz, uint8_t cr);
board_io_status_t radio_lora_SetPacketConfig(radio_id_t radio, uint16_t preamble_len,
                                             bool crc_on, bool iq_invert);
board_io_status_t radio_lora_SetSyncWord(radio_id_t radio, uint16_t sync_word);
board_io_status_t radio_lora_SetTxPower(radio_id_t radio, int8_t power_dbm);
board_io_status_t radio_lora_SetStandby(radio_id_t radio);
board_io_status_t radio_lora_StartRx(radio_id_t radio);
board_io_status_t radio_lora_StartTx(radio_id_t radio, const uint8_t *data, uint8_t length);
board_io_status_t radio_lora_ProcessIrq(radio_id_t radio, radio_packet_t *rx_out,
                                        bool *rx_ready);

void radio_lora_GetState(radio_id_t radio, radio_state_t *out);
void radio_lora_SetCoex(bool enable);
bool radio_lora_GetCoex(void);
void radio_lora_SetMeshRoute(radio_mesh_route_t route);
radio_mesh_route_t radio_lora_GetMeshRoute(void);

#endif
