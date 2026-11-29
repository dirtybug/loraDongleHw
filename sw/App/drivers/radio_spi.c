#include "radio_spi.h"
#include <string.h>

#define SX_CMD_SET_SLEEP             0x84U
#define SX_CMD_SET_STANDBY           0x80U
#define SX_CMD_SET_TX                0x83U
#define SX_CMD_SET_RX                0x82U
#define SX_CMD_SET_RX_DUTY_CYCLE     0x94U
#define SX_CMD_SET_PACKET_TYPE       0x8AU
#define SX_CMD_SET_RF_FREQUENCY      0x86U
#define SX_CMD_SET_PA_CONFIG         0x95U
#define SX_CMD_SET_TX_PARAMS         0x8EU
#define SX_CMD_SET_BUF_BASE_ADDR     0x8FU
#define SX_CMD_SET_MOD_PARAMS        0x8BU
#define SX_CMD_SET_PKT_PARAMS        0x8CU
#define SX_CMD_SET_DIO_IRQ_PARAMS    0x08U
#define SX_CMD_GET_IRQ_STATUS        0x12U
#define SX_CMD_CLEAR_IRQ_STATUS      0x02U
#define SX_CMD_GET_RX_BUF_STATUS     0x13U
#define SX_CMD_GET_PKT_STATUS        0x14U
#define SX_CMD_GET_STATUS            0xC0U
#define SX_CMD_WRITE_REGISTER        0x0DU
#define SX_CMD_READ_REGISTER         0x1DU
#define SX_CMD_WRITE_BUFFER          0x0EU
#define SX_CMD_READ_BUFFER           0x1EU
#define SX_CMD_CALIBRATE             0x89U
#define SX_CMD_CALIBRATE_IMAGE       0x98U
#define SX_CMD_SET_REGULATOR_MODE    0x96U
#define SX_CMD_SET_DIO3_TCXO_CTRL    0x97U
#define SX_REG_LORA_SYNC_WORD_MSB    0x0740U

#define RADIO_MAX_FRAME_SIZE         (4U + 255U)
#define RADIO_COMMAND_TIMEOUT        100U
#define RADIO_TX_BASE_ADDR           0x00U
#define RADIO_RX_BASE_ADDR           0x80U

/* Static per-radio DMA frames avoid placing 518 B on caller thread stacks. */
static uint8_t radio_tx_buf[RADIO_COUNT][RADIO_MAX_FRAME_SIZE];
static uint8_t radio_rx_buf[RADIO_COUNT][RADIO_MAX_FRAME_SIZE];
static osMutexId_t radio_spi_mutex[RADIO_COUNT];
static osMutexId_t radio_coex_mutex;

static bool coex_enabled = true;
static bool peer_paused_for_tx[RADIO_COUNT];
static radio_mesh_route_t mesh_route = MESH_ROUTE_433;

static radio_state_t radio_states[RADIO_COUNT] = {
    {
        .powered = false,
        .mode = RADIO_MODE_OFF,
        .cfg = {
            .freq_hz = 433125000U,
            .bw_khz = 125U,
            .preamble_len = 8U,
            .sync_word = 0x1424U,
            .sf = 7U,
            .cr = 5U,
            .tx_power_dbm = 14,
            .crc_on = true,
            .iq_invert = false
        },
        .last_rssi_dbm = 0,
        .last_snr_db = 0,
        .tx_count = 0U,
        .rx_count = 0U,
        .crc_err_count = 0U,
        .last_irq = 0U
    },
    {
        .powered = false,
        .mode = RADIO_MODE_OFF,
        .cfg = {
            .freq_hz = 868100000U,
            .bw_khz = 125U,
            .preamble_len = 8U,
            .sync_word = 0x1424U,
            .sf = 7U,
            .cr = 5U,
            .tx_power_dbm = 14,
            .crc_on = true,
            .iq_invert = false
        },
        .last_rssi_dbm = 0,
        .last_snr_db = 0,
        .tx_count = 0U,
        .rx_count = 0U,
        .crc_err_count = 0U,
        .last_irq = 0U
    }
};

static bool radio_valid(radio_id_t radio)
{
    return (radio == RADIO_433) || (radio == RADIO_868);
}

static radio_id_t radio_peer(radio_id_t radio)
{
    return (radio == RADIO_433) ? RADIO_868 : RADIO_433;
}

static board_io_port_t radio_spi_port(radio_id_t radio)
{
    return (radio == RADIO_433) ? IO_SPI433 : IO_SPI868;
}

osStatus_t radio_spi_Init(void)
{
    const osMutexAttr_t attr = {
        .name = "RADIO_MTX",
        .attr_bits = osMutexRecursive | osMutexPrioInherit,
        .cb_mem = NULL,
        .cb_size = 0U
    };
    for (uint32_t i = 0U; i < (uint32_t)RADIO_COUNT; ++i) {
        if (radio_spi_mutex[i] == NULL) {
            radio_spi_mutex[i] = osMutexNew(&attr);
            if (radio_spi_mutex[i] == NULL) {
                return osErrorNoMemory;
            }
        }
    }
    if (radio_coex_mutex == NULL) {
        radio_coex_mutex = osMutexNew(&attr);
        if (radio_coex_mutex == NULL) {
            return osErrorNoMemory;
        }
    }
    return osOK;
}

static board_io_status_t radio_spi_exchange(radio_id_t radio, const uint8_t *header,
                                            uint8_t header_size, const uint8_t *write_data,
                                            uint8_t *read_data, uint8_t size)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    uint32_t idx = (uint32_t)radio;
    if ((radio_spi_mutex[idx] == NULL) ||
        (osMutexAcquire(radio_spi_mutex[idx], RADIO_COMMAND_TIMEOUT) != osOK)) {
        return IO_TIMEOUT;
    }

    uint8_t *tx = radio_tx_buf[idx];
    uint8_t *rx = radio_rx_buf[idx];
    uint16_t total = (uint16_t)header_size + (uint16_t)size;
    (void)memcpy(tx, header, header_size);
    if (write_data != NULL) {
        (void)memcpy(&tx[header_size], write_data, size);
    } else if (size != 0U) {
        (void)memset(&tx[header_size], 0, size);
    } else {
        /* Header-only command. */
    }

    board_io_status_t result = board_io_Transfer(radio_spi_port(radio), tx, rx, total,
                                                 RADIO_COMMAND_TIMEOUT);
    if ((result == IO_OK) && (read_data != NULL) && (size != 0U)) {
        (void)memcpy(read_data, &rx[header_size], size);
    }
    (void)osMutexRelease(radio_spi_mutex[idx]);
    return result;
}

board_io_status_t radio_spi_WriteCommand(radio_id_t radio, uint8_t opcode,
                                         const uint8_t *parameters, uint8_t length)
{
    if (((parameters == NULL) && (length != 0U)) ||
        (opcode == SX_CMD_SET_SLEEP) || (opcode == SX_CMD_SET_RX_DUTY_CYCLE)) {
        return IO_INVALID;
    }
    return radio_spi_exchange(radio, &opcode, 1U, parameters, NULL, length);
}

board_io_status_t radio_spi_ReadCommand(radio_id_t radio, uint8_t opcode,
                                        uint8_t *response, uint8_t length)
{
    if ((response == NULL) || (length == 0U) || (opcode == SX_CMD_GET_STATUS) ||
        (opcode == SX_CMD_SET_SLEEP) || (opcode == SX_CMD_SET_RX_DUTY_CYCLE)) {
        return IO_INVALID;
    }
    const uint8_t header[2] = { opcode, 0U };
    return radio_spi_exchange(radio, header, (uint8_t)sizeof(header), NULL, response, length);
}

board_io_status_t radio_spi_GetStatus(radio_id_t radio, radio_chip_status_t *status)
{
    if (status == NULL) {
        return IO_INVALID;
    }
    const uint8_t opcode = SX_CMD_GET_STATUS;
    uint8_t raw = 0U;
    board_io_status_t result = radio_spi_exchange(radio, &opcode, 1U, NULL, &raw, 1U);
    if (result == IO_OK) {
        if ((raw == 0U) || (raw == 0xFFU)) {
            return IO_HARDWARE_ERROR;
        }
        status->mode = (uint8_t)((raw >> 4U) & 7U);
        status->command = (uint8_t)((raw >> 1U) & 7U);
    }
    return result;
}

board_io_status_t radio_spi_ReadRegisters(radio_id_t radio, uint16_t address,
                                          uint8_t *data, uint8_t length)
{
    if ((data == NULL) || (length == 0U) || (((uint32_t)address + (uint32_t)length) > 65536U)) {
        return IO_INVALID;
    }
    const uint8_t header[4] = {
        SX_CMD_READ_REGISTER, (uint8_t)(address >> 8U), (uint8_t)(address & 0xFFU), 0U
    };
    return radio_spi_exchange(radio, header, (uint8_t)sizeof(header), NULL, data, length);
}

board_io_status_t radio_spi_WriteRegisters(radio_id_t radio, uint16_t address,
                                           const uint8_t *data, uint8_t length)
{
    if ((data == NULL) || (length == 0U) || (((uint32_t)address + (uint32_t)length) > 65536U)) {
        return IO_INVALID;
    }
    const uint8_t header[3] = {
        SX_CMD_WRITE_REGISTER, (uint8_t)(address >> 8U), (uint8_t)(address & 0xFFU)
    };
    return radio_spi_exchange(radio, header, (uint8_t)sizeof(header), data, NULL, length);
}

board_io_status_t radio_spi_ReadFifo(radio_id_t radio, uint8_t offset,
                                     uint8_t *data, uint8_t length)
{
    if ((data == NULL) || (length == 0U)) {
        return IO_INVALID;
    }
    const uint8_t header[3] = { SX_CMD_READ_BUFFER, offset, 0U };
    return radio_spi_exchange(radio, header, (uint8_t)sizeof(header), NULL, data, length);
}

board_io_status_t radio_spi_WriteFifo(radio_id_t radio, uint8_t offset,
                                      const uint8_t *data, uint8_t length)
{
    if ((data == NULL) || (length == 0U)) {
        return IO_INVALID;
    }
    const uint8_t header[2] = { SX_CMD_WRITE_BUFFER, offset };
    return radio_spi_exchange(radio, header, (uint8_t)sizeof(header), data, NULL, length);
}

board_io_status_t radio_spi_GetIrqStatus(radio_id_t radio, uint16_t *flags)
{
    if (flags == NULL) {
        return IO_INVALID;
    }
    uint8_t response[2] = { 0U, 0U };
    board_io_status_t result = radio_spi_ReadCommand(radio, SX_CMD_GET_IRQ_STATUS, response,
                                                     (uint8_t)sizeof(response));
    if (result == IO_OK) {
        *flags = (uint16_t)(((uint16_t)response[0] << 8U) | (uint16_t)response[1]);
    }
    return result;
}

board_io_status_t radio_spi_ClearIrqStatus(radio_id_t radio, uint16_t flags)
{
    const uint8_t args[2] = { (uint8_t)(flags >> 8U), (uint8_t)(flags & 0xFFU) };
    return radio_spi_WriteCommand(radio, SX_CMD_CLEAR_IRQ_STATUS, args, (uint8_t)sizeof(args));
}

static uint8_t radio_bw_to_reg(uint16_t bw_khz, bool *valid)
{
    *valid = true;
    switch (bw_khz) {
    case 125U:
        return 0x04U;
    case 250U:
        return 0x05U;
    case 500U:
        return 0x06U;
    default:
        *valid = false;
        return 0x04U;
    }
}

static board_io_status_t radio_apply_frequency(radio_id_t radio, uint32_t freq_hz)
{
    /* 32 MHz = 2^11 * 15625 => (freq_hz * 2^25) / 32000000 = (freq_hz * 16384) / 15625. */
    uint32_t q = freq_hz / 15625U;
    uint32_t r = freq_hz % 15625U;
    uint32_t reg = (q << 14U) + ((r << 14U) / 15625U);
    const uint8_t args[4] = {
        (uint8_t)((reg >> 24U) & 0xFFU),
        (uint8_t)((reg >> 16U) & 0xFFU),
        (uint8_t)((reg >> 8U) & 0xFFU),
        (uint8_t)(reg & 0xFFU)
    };
    return radio_spi_WriteCommand(radio, SX_CMD_SET_RF_FREQUENCY, args, (uint8_t)sizeof(args));
}

static board_io_status_t radio_apply_modulation(radio_id_t radio, uint8_t sf,
                                                uint16_t bw_khz, uint8_t cr)
{
    bool bw_ok = false;
    uint8_t bw_reg = radio_bw_to_reg(bw_khz, &bw_ok);
    if ((!bw_ok) || (sf < 5U) || (sf > 12U) || (cr < 5U) || (cr > 8U)) {
        return IO_INVALID;
    }
    uint8_t cr_reg = (uint8_t)(cr - 4U);
    uint8_t ldro = (((sf >= 11U) && (bw_khz == 125U)) ||
                    ((sf == 12U) && (bw_khz == 250U))) ? 1U : 0U;
    const uint8_t args[4] = { sf, bw_reg, cr_reg, ldro };
    return radio_spi_WriteCommand(radio, SX_CMD_SET_MOD_PARAMS, args, (uint8_t)sizeof(args));
}

static board_io_status_t radio_apply_packet_params(radio_id_t radio, uint8_t payload_len)
{
    const radio_lora_cfg_t *cfg = &radio_states[radio].cfg;
    const uint8_t args[6] = {
        (uint8_t)(cfg->preamble_len >> 8U),
        (uint8_t)(cfg->preamble_len & 0xFFU),
        0x00U,
        payload_len,
        cfg->crc_on ? 0x01U : 0x00U,
        cfg->iq_invert ? 0x01U : 0x00U
    };
    return radio_spi_WriteCommand(radio, SX_CMD_SET_PKT_PARAMS, args, (uint8_t)sizeof(args));
}

static board_io_status_t radio_apply_sync_word(radio_id_t radio, uint16_t sync_word)
{
    const uint8_t sw[2] = {
        (uint8_t)(sync_word >> 8U),
        (uint8_t)(sync_word & 0xFFU)
    };
    return radio_spi_WriteRegisters(radio, SX_REG_LORA_SYNC_WORD_MSB, sw, 2U);
}

static board_io_status_t radio_apply_tx_power(radio_id_t radio, int8_t power_dbm)
{
    if ((power_dbm < -9) || (power_dbm > 22)) {
        return IO_INVALID;
    }
    const uint8_t pa_args[4] = { 0x04U, 0x07U, 0x00U, 0x01U };
    board_io_status_t st = radio_spi_WriteCommand(radio, SX_CMD_SET_PA_CONFIG, pa_args,
                                                  (uint8_t)sizeof(pa_args));
    if (st != IO_OK) {
        return st;
    }
    const uint8_t tx_args[2] = { (uint8_t)power_dbm, 0x04U /* SET_RAMP_200U */ };
    return radio_spi_WriteCommand(radio, SX_CMD_SET_TX_PARAMS, tx_args, (uint8_t)sizeof(tx_args));
}

board_io_status_t radio_spi_SetPower(radio_id_t radio, bool enable)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    board_io_status_t st = board_io_RadioPower(radio_spi_port(radio), enable);
    if (st != IO_OK) {
        radio_states[radio].powered = false;
        radio_states[radio].mode = RADIO_MODE_OFF;
        return st;
    }
    if (!enable) {
        radio_states[radio].powered = false;
        radio_states[radio].mode = RADIO_MODE_OFF;
        peer_paused_for_tx[radio] = false;
        return IO_OK;
    }
    radio_states[radio].powered = true;
    radio_states[radio].mode = RADIO_MODE_STBY;
    return radio_lora_Configure(radio);
}

board_io_status_t radio_lora_Configure(radio_id_t radio)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    if (!radio_states[radio].powered) {
        return IO_NOT_READY;
    }

    const uint8_t stby_rc[1] = { 0x00U };
    const uint8_t tcxo[4] = { 0x02U /* 1.8 V */, 0x00U, 0x01U, 0x40U /* 5 ms */ };
    const uint8_t dcdc[1] = { 0x01U };
    const uint8_t cal_all[1] = { 0x7FU };
    const uint8_t cal_img_433[2] = { 0x6BU, 0x6FU };
    const uint8_t cal_img_868[2] = { 0xD7U, 0xDBU };
    const uint8_t pkt_lora[1] = { 0x01U };
    const uint8_t buf_addr[2] = { RADIO_TX_BASE_ADDR, RADIO_RX_BASE_ADDR };
    const uint8_t irq_cfg[8] = {
        (uint8_t)(RADIO_IRQ_ALL_MASK >> 8U), (uint8_t)(RADIO_IRQ_ALL_MASK & 0xFFU),
        (uint8_t)(RADIO_IRQ_ALL_MASK >> 8U), (uint8_t)(RADIO_IRQ_ALL_MASK & 0xFFU),
        0x00U, 0x00U, 0x00U, 0x00U
    };

    board_io_status_t st = board_io_RadioSetRfSwitch(radio_spi_port(radio), RF_SWITCH_OFF);
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_STANDBY, stby_rc, 1U);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_DIO3_TCXO_CTRL, tcxo, 4U);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_REGULATOR_MODE, dcdc, 1U);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_CALIBRATE, cal_all, 1U);
    }
    if (st == IO_OK) {
        const uint8_t *img = (radio == RADIO_433) ? cal_img_433 : cal_img_868;
        st = radio_spi_WriteCommand(radio, SX_CMD_CALIBRATE_IMAGE, img, 2U);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_PACKET_TYPE, pkt_lora, 1U);
    }
    if (st == IO_OK) {
        st = radio_apply_frequency(radio, radio_states[radio].cfg.freq_hz);
    }
    if (st == IO_OK) {
        st = radio_apply_tx_power(radio, radio_states[radio].cfg.tx_power_dbm);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_BUF_BASE_ADDR, buf_addr, 2U);
    }
    if (st == IO_OK) {
        st = radio_apply_modulation(radio, radio_states[radio].cfg.sf,
                                    radio_states[radio].cfg.bw_khz,
                                    radio_states[radio].cfg.cr);
    }
    if (st == IO_OK) {
        st = radio_apply_packet_params(radio, RADIO_MAX_PAYLOAD);
    }
    if (st == IO_OK) {
        st = radio_apply_sync_word(radio, radio_states[radio].cfg.sync_word);
    }
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_DIO_IRQ_PARAMS, irq_cfg, 8U);
    }
    if (st == IO_OK) {
        st = radio_spi_ClearIrqStatus(radio, 0xFFFFU);
    }
    if (st == IO_OK) {
        radio_states[radio].mode = RADIO_MODE_STBY;
    }
    return st;
}

board_io_status_t radio_lora_SetFrequency(radio_id_t radio, uint32_t freq_hz)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    if ((radio == RADIO_433) && ((freq_hz < 410000000U) || (freq_hz > 493000000U))) {
        return IO_INVALID;
    }
    if ((radio == RADIO_868) && ((freq_hz < 850000000U) || (freq_hz > 930000000U))) {
        return IO_INVALID;
    }
    radio_states[radio].cfg.freq_hz = freq_hz;
    if (!radio_states[radio].powered) {
        return IO_OK;
    }
    return radio_apply_frequency(radio, freq_hz);
}

board_io_status_t radio_lora_SetModulation(radio_id_t radio, uint8_t sf,
                                           uint16_t bw_khz, uint8_t cr)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    bool bw_ok = false;
    (void)radio_bw_to_reg(bw_khz, &bw_ok);
    if ((!bw_ok) || (sf < 5U) || (sf > 12U) || (cr < 5U) || (cr > 8U)) {
        return IO_INVALID;
    }
    radio_states[radio].cfg.sf = sf;
    radio_states[radio].cfg.bw_khz = bw_khz;
    radio_states[radio].cfg.cr = cr;
    if (!radio_states[radio].powered) {
        return IO_OK;
    }
    return radio_apply_modulation(radio, sf, bw_khz, cr);
}

board_io_status_t radio_lora_SetPacketConfig(radio_id_t radio, uint16_t preamble_len,
                                             bool crc_on, bool iq_invert)
{
    if ((!radio_valid(radio)) || (preamble_len < 4U)) {
        return IO_INVALID;
    }
    radio_states[radio].cfg.preamble_len = preamble_len;
    radio_states[radio].cfg.crc_on = crc_on;
    radio_states[radio].cfg.iq_invert = iq_invert;
    if (!radio_states[radio].powered) {
        return IO_OK;
    }
    return radio_apply_packet_params(radio, RADIO_MAX_PAYLOAD);
}

board_io_status_t radio_lora_SetSyncWord(radio_id_t radio, uint16_t sync_word)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    radio_states[radio].cfg.sync_word = sync_word;
    if (!radio_states[radio].powered) {
        return IO_OK;
    }
    return radio_apply_sync_word(radio, sync_word);
}

board_io_status_t radio_lora_SetTxPower(radio_id_t radio, int8_t power_dbm)
{
    if ((!radio_valid(radio)) || (power_dbm < -9) || (power_dbm > 22)) {
        return IO_INVALID;
    }
    radio_states[radio].cfg.tx_power_dbm = power_dbm;
    if (!radio_states[radio].powered) {
        return IO_OK;
    }
    return radio_apply_tx_power(radio, power_dbm);
}

board_io_status_t radio_lora_SetStandby(radio_id_t radio)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    if (!radio_states[radio].powered) {
        return IO_NOT_READY;
    }
    const uint8_t stby_rc[1] = { 0x00U };
    board_io_status_t st = board_io_RadioSetRfSwitch(radio_spi_port(radio), RF_SWITCH_OFF);
    if (st == IO_OK) {
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_STANDBY, stby_rc, 1U);
    }
    if (st == IO_OK) {
        radio_states[radio].mode = RADIO_MODE_STBY;
    }
    return st;
}

board_io_status_t radio_lora_StartRx(radio_id_t radio)
{
    if (!radio_valid(radio)) {
        return IO_INVALID;
    }
    if (!radio_states[radio].powered) {
        return IO_NOT_READY;
    }
    if (osMutexAcquire(radio_coex_mutex, RADIO_COMMAND_TIMEOUT) != osOK) {
        return IO_TIMEOUT;
    }
    radio_id_t peer = radio_peer(radio);
    if (coex_enabled && (radio_states[peer].mode == RADIO_MODE_TX)) {
        peer_paused_for_tx[peer] = true;
        (void)osMutexRelease(radio_coex_mutex);
        return IO_BUSY;
    }

    board_io_status_t st = radio_apply_packet_params(radio, RADIO_MAX_PAYLOAD);
    if (st == IO_OK) {
        st = radio_spi_ClearIrqStatus(radio, RADIO_IRQ_ALL_MASK);
    }
    if (st == IO_OK) {
        st = board_io_RadioSetRfSwitch(radio_spi_port(radio), RF_SWITCH_RX);
    }
    if (st == IO_OK) {
        const uint8_t rx_cont[3] = { 0xFFU, 0xFFU, 0xFFU };
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_RX, rx_cont, 3U);
    }
    if (st == IO_OK) {
        radio_states[radio].mode = RADIO_MODE_RX;
    }
    (void)osMutexRelease(radio_coex_mutex);
    return st;
}

board_io_status_t radio_lora_StartTx(radio_id_t radio, const uint8_t *data, uint8_t length)
{
    if ((!radio_valid(radio)) || (data == NULL) || (length == 0U) ||
        (length > RADIO_MAX_PAYLOAD)) {
        return IO_INVALID;
    }
    if (!radio_states[radio].powered) {
        return IO_NOT_READY;
    }
    if (board_io_IsUsbSuspended()) {
        return IO_NOT_READY;
    }
    if (osMutexAcquire(radio_coex_mutex, RADIO_COMMAND_TIMEOUT) != osOK) {
        return IO_TIMEOUT;
    }

    radio_id_t peer = radio_peer(radio);
    if (coex_enabled && (radio_states[peer].mode == RADIO_MODE_TX)) {
        (void)osMutexRelease(radio_coex_mutex);
        return IO_BUSY;
    }
    if (coex_enabled && radio_states[peer].powered && (radio_states[peer].mode == RADIO_MODE_RX)) {
        (void)radio_lora_SetStandby(peer);
        peer_paused_for_tx[radio] = true;
    }

    board_io_status_t st = radio_apply_packet_params(radio, length);
    if (st == IO_OK) {
        st = radio_spi_WriteFifo(radio, RADIO_TX_BASE_ADDR, data, length);
    }
    if (st == IO_OK) {
        st = radio_spi_ClearIrqStatus(radio, RADIO_IRQ_ALL_MASK);
    }
    if (st == IO_OK) {
        st = board_io_RadioSetRfSwitch(radio_spi_port(radio), RF_SWITCH_TX);
    }
    if (st == IO_OK) {
        const uint8_t tx_timeout[3] = { 0x01U, 0xF4U, 0x00U };
        st = radio_spi_WriteCommand(radio, SX_CMD_SET_TX, tx_timeout, 3U);
    }
    if (st == IO_OK) {
        radio_states[radio].mode = RADIO_MODE_TX;
    } else if (peer_paused_for_tx[radio]) {
        peer_paused_for_tx[radio] = false;
        (void)radio_lora_StartRx(peer);
    } else {
        /* Leave peer unchanged on TX start error. */
    }
    (void)osMutexRelease(radio_coex_mutex);
    return st;
}

board_io_status_t radio_lora_ProcessIrq(radio_id_t radio, radio_packet_t *rx_out,
                                        bool *rx_ready)
{
    if ((!radio_valid(radio)) || (rx_ready == NULL)) {
        return IO_INVALID;
    }
    *rx_ready = false;
    if (!radio_states[radio].powered) {
        return IO_NOT_READY;
    }

    uint16_t flags = 0U;
    board_io_status_t st = radio_spi_GetIrqStatus(radio, &flags);
    if (st != IO_OK) {
        return st;
    }
    radio_states[radio].last_irq = flags;
    if (flags == 0U) {
        return IO_OK;
    }
    (void)radio_spi_ClearIrqStatus(radio, flags);

    if ((flags & RADIO_IRQ_CRC_ERR) != 0U) {
        radio_states[radio].crc_err_count++;
    }

    if (((flags & RADIO_IRQ_RX_DONE) != 0U) && ((flags & RADIO_IRQ_CRC_ERR) == 0U)) {
        uint8_t buf_stat[2] = { 0U, 0U };
        uint8_t pkt_stat[3] = { 0U, 0U, 0U };
        if (radio_spi_ReadCommand(radio, SX_CMD_GET_RX_BUF_STATUS, buf_stat, 2U) == IO_OK) {
            uint8_t len = buf_stat[0];
            uint8_t start_ptr = buf_stat[1];
            if ((len > 0U) && (len <= RADIO_MAX_PAYLOAD) && (rx_out != NULL)) {
                if (radio_spi_ReadFifo(radio, start_ptr, rx_out->data, len) == IO_OK) {
                    rx_out->length = len;
                    if (radio_spi_ReadCommand(radio, SX_CMD_GET_PKT_STATUS, pkt_stat, 3U) == IO_OK) {
                        rx_out->rssi_dbm = (int16_t)(-((int16_t)pkt_stat[0] / 2));
                        rx_out->snr_db = (int8_t)((int8_t)pkt_stat[1] / 4);
                        radio_states[radio].last_rssi_dbm = rx_out->rssi_dbm;
                        radio_states[radio].last_snr_db = rx_out->snr_db;
                    }
                    radio_states[radio].rx_count++;
                    *rx_ready = true;
                }
            }
        }
    }

    if ((flags & (RADIO_IRQ_TX_DONE | RADIO_IRQ_TIMEOUT)) != 0U) {
        if ((flags & RADIO_IRQ_TX_DONE) != 0U) {
            radio_states[radio].tx_count++;
        }
        (void)board_io_RadioSetRfSwitch(radio_spi_port(radio), RF_SWITCH_OFF);
        radio_states[radio].mode = RADIO_MODE_STBY;
        if (peer_paused_for_tx[radio]) {
            peer_paused_for_tx[radio] = false;
            (void)radio_lora_StartRx(radio_peer(radio));
        }
        (void)radio_lora_StartRx(radio);
    }

    return IO_OK;
}

void radio_lora_GetState(radio_id_t radio, radio_state_t *out)
{
    if ((out != NULL) && radio_valid(radio)) {
        *out = radio_states[radio];
    }
}

void radio_lora_SetCoex(bool enable)
{
    coex_enabled = enable;
}

bool radio_lora_GetCoex(void)
{
    return coex_enabled;
}

void radio_lora_SetMeshRoute(radio_mesh_route_t route)
{
    mesh_route = route;
}

radio_mesh_route_t radio_lora_GetMeshRoute(void)
{
    return mesh_route;
}
