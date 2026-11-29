#include "at.h"
#include "board_io.h"
#include "radio_spi.h"
#include <string.h>

/* ---------------- Deterministic formatters (no stdio.h) ---------------- */

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} at_buf_t;

static void at_buf_init(at_buf_t *out, char *buf, size_t cap)
{
    out->buf = buf;
    out->cap = cap;
    out->len = 0U;
    if (cap > 0U) {
        buf[0] = '\0';
    }
}

static void at_buf_ch(at_buf_t *out, char ch)
{
    if ((out->cap > 0U) && ((out->len + 1U) < out->cap)) {
        out->buf[out->len] = ch;
        out->len++;
        out->buf[out->len] = '\0';
    }
}

static void at_buf_str(at_buf_t *out, const char *s)
{
    for (size_t i = 0U; s[i] != '\0'; ++i) {
        at_buf_ch(out, s[i]);
    }
}

static void at_buf_u32(at_buf_t *out, uint32_t value)
{
    char tmp[12];
    uint32_t n = 0U;
    if (value == 0U) {
        at_buf_ch(out, '0');
        return;
    }
    while (value > 0U) {
        tmp[n] = (char)('0' + (value % 10U));
        n++;
        value /= 10U;
    }
    while (n > 0U) {
        n--;
        at_buf_ch(out, tmp[n]);
    }
}

static void at_buf_i32(at_buf_t *out, int32_t value)
{
    if (value < 0) {
        at_buf_ch(out, '-');
        uint32_t mag = (uint32_t)(-(value + 1)) + 1U;
        at_buf_u32(out, mag);
    } else {
        at_buf_u32(out, (uint32_t)value);
    }
}

static void at_buf_hex(at_buf_t *out, uint32_t value, uint8_t digits)
{
    static const char hex_chars[17] = "0123456789ABCDEF";
    for (uint8_t i = digits; i > 0U; --i) {
        uint8_t shift = (uint8_t)((i - 1U) * 4U);
        at_buf_ch(out, hex_chars[(value >> shift) & 0x0FU]);
    }
}

static void at_reply_ok(char *reply, size_t size)
{
    at_buf_t b;
    at_buf_init(&b, reply, size);
    at_buf_str(&b, "OK\r\n");
}

/* ---------------- Parameter parsers ---------------- */

static bool at_parse_u32(const char *s, uint32_t *out)
{
    if ((s == NULL) || (s[0] == '\0')) {
        return false;
    }
    uint32_t val = 0U;
    for (size_t i = 0U; s[i] != '\0'; ++i) {
        if ((s[i] < '0') || (s[i] > '9')) {
            return false;
        }
        uint32_t d = (uint32_t)(s[i] - '0');
        if (val > ((UINT32_MAX - d) / 10U)) {
            return false;
        }
        val = (val * 10U) + d;
    }
    *out = val;
    return true;
}

static bool at_parse_i32(const char *s, int32_t *out)
{
    if ((s == NULL) || (s[0] == '\0')) {
        return false;
    }
    bool neg = false;
    size_t idx = 0U;
    if (s[0] == '-') {
        neg = true;
        idx = 1U;
    } else if (s[0] == '+') {
        idx = 1U;
    } else {
        /* Positive integer. */
    }
    uint32_t mag = 0U;
    if (!at_parse_u32(&s[idx], &mag)) {
        return false;
    }
    if (neg) {
        if (mag > 2147483648U) {
            return false;
        }
        *out = -(int32_t)mag;
    } else {
        if (mag > 2147483647U) {
            return false;
        }
        *out = (int32_t)mag;
    }
    return true;
}

static bool at_hex_nibble(char ch, uint8_t *out)
{
    if ((ch >= '0') && (ch <= '9')) {
        *out = (uint8_t)(ch - '0');
        return true;
    }
    if ((ch >= 'A') && (ch <= 'F')) {
        *out = (uint8_t)(ch - 'A' + 10);
        return true;
    }
    return false;
}

static bool at_parse_hex(const char *s, uint32_t *u32_out, const char **raw_out, uint16_t *len_out)
{
    if ((s == NULL) || (s[0] == '\0')) {
        return false;
    }
    size_t idx = 0U;
    if ((s[0] == '0') && (s[1] == 'X')) {
        idx = 2U;
    }
    const char *hex = &s[idx];
    size_t hlen = strlen(hex);
    if (hlen == 0U) {
        return false;
    }
    uint32_t val = 0U;
    for (size_t i = 0U; i < hlen; ++i) {
        uint8_t nib = 0U;
        if (!at_hex_nibble(hex[i], &nib)) {
            return false;
        }
        if (i < 8U) {
            val = (val << 4U) | (uint32_t)nib;
        }
    }
    *u32_out = val;
    *raw_out = hex;
    *len_out = (uint16_t)hlen;
    return true;
}

static bool at_parse_arg(at_param_type_t type, const char *token, at_arg_t *arg)
{
    (void)memset(arg, 0, sizeof(*arg));
    arg->type = type;
    arg->str = token;
    arg->str_len = (uint16_t)strlen(token);

    switch (type) {
    case AT_PARAM_UINT:
        return at_parse_u32(token, &arg->u32);

    case AT_PARAM_INT:
        return at_parse_i32(token, &arg->i32);

    case AT_PARAM_BOOL:
        if ((strcmp(token, "1") == 0) || (strcmp(token, "ON") == 0)) {
            arg->flag = true;
            return true;
        }
        if ((strcmp(token, "0") == 0) || (strcmp(token, "OFF") == 0)) {
            arg->flag = false;
            return true;
        }
        return false;

    case AT_PARAM_HEX:
        return at_parse_hex(token, &arg->u32, &arg->str, &arg->str_len);

    case AT_PARAM_STR:
        return arg->str_len > 0U;

    case AT_PARAM_NONE:
    default:
        return false;
    }
}

static const char *at_mode_name(radio_mode_t mode)
{
    switch (mode) {
    case RADIO_MODE_OFF:  return "OFF";
    case RADIO_MODE_STBY: return "STBY";
    case RADIO_MODE_RX:   return "RX";
    case RADIO_MODE_TX:   return "TX";
    default:              return "UNK";
    }
}

static const char *at_mesh_name(radio_mesh_route_t route)
{
    switch (route) {
    case MESH_ROUTE_433:  return "433";
    case MESH_ROUTE_868:  return "868";
    case MESH_ROUTE_DUAL: return "DUAL";
    case MESH_ROUTE_OFF:
    default:              return "OFF";
    }
}

static radio_id_t at_target_radio(at_target_t target)
{
    return (target == AT_TARGET_433) ? RADIO_433 : RADIO_868;
}

static const char *at_target_tag(at_target_t target)
{
    return (target == AT_TARGET_433) ? "433" : "868";
}

/* ---------------- Forward declaration of command table ---------------- */

static const at_cmd_entry_t at_cmd_table[];
static size_t at_cmd_table_count(void);

/* ---------------- System / Control handlers ---------------- */

static bool at_cmd_ping(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)target;
    (void)args;
    (void)argc;
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_ver(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    (void)target;
    (void)args;
    (void)argc;
    at_buf_t b;
    at_buf_init(&b, reply, size);
    at_buf_str(&b, "+VER:LoRa_DualBand_R2,STM32G0B1,433+868\r\nOK\r\n");
    return true;
}

static bool at_cmd_help(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)target;
    at_buf_t b;
    at_buf_init(&b, reply, size);
    if (argc == 0U) {
        at_buf_str(&b, "+HELP:GROUPS=SYS,433,868,ALL (AT+HELP=<GROUP>)\r\nOK\r\n");
        return true;
    }

    at_target_t filter = AT_TARGET_SYS;
    if (strcmp(args[0].str, "SYS") == 0) {
        filter = AT_TARGET_SYS;
    } else if (strcmp(args[0].str, "433") == 0) {
        filter = AT_TARGET_433;
    } else if (strcmp(args[0].str, "868") == 0) {
        filter = AT_TARGET_868;
    } else if (strcmp(args[0].str, "ALL") == 0) {
        filter = AT_TARGET_ALL;
    } else {
        return false;
    }

    at_buf_str(&b, "+HELP:");
    size_t count = at_cmd_table_count();
    bool first = true;
    for (size_t i = 0U; i < count; ++i) {
        if (at_cmd_table[i].target == filter) {
            if (!first) {
                at_buf_ch(&b, ',');
            }
            at_buf_str(&b, at_cmd_table[i].cmd);
            first = false;
        }
    }
    at_buf_str(&b, "\r\nOK\r\n");
    return true;
}

static bool at_cmd_sys(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    (void)target;
    (void)args;
    (void)argc;
    radio_state_t r433;
    radio_state_t r868;
    radio_lora_GetState(RADIO_433, &r433);
    radio_lora_GetState(RADIO_868, &r868);

    at_buf_t b;
    at_buf_init(&b, reply, size);
    at_buf_str(&b, "+SYS:USB=");
    at_buf_u32(&b, board_io_IsUsbPowerEnabled() ? 1U : 0U);
    at_buf_str(&b, ",SUSP=");
    at_buf_u32(&b, board_io_IsUsbSuspended() ? 1U : 0U);
    at_buf_str(&b, ",COEX=");
    at_buf_u32(&b, radio_lora_GetCoex() ? 1U : 0U);
    at_buf_str(&b, ",MESH=");
    at_buf_str(&b, at_mesh_name(radio_lora_GetMeshRoute()));
    at_buf_str(&b, ",433=");
    at_buf_str(&b, at_mode_name(r433.mode));
    at_buf_str(&b, ",868=");
    at_buf_str(&b, at_mode_name(r868.mode));
    at_buf_str(&b, "\r\nOK\r\n");
    return true;
}

static bool at_cmd_coex(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)target;
    if (argc == 0U) {
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_str(&b, "+COEX:");
        at_buf_u32(&b, radio_lora_GetCoex() ? 1U : 0U);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    radio_lora_SetCoex(args[0].flag);
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_mesh(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)target;
    if (argc == 0U) {
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_str(&b, "+MESH:");
        at_buf_str(&b, at_mesh_name(radio_lora_GetMeshRoute()));
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    const char *sel = args[0].str;
    if (strcmp(sel, "OFF") == 0) {
        radio_lora_SetMeshRoute(MESH_ROUTE_OFF);
    } else if (strcmp(sel, "433") == 0) {
        radio_lora_SetMeshRoute(MESH_ROUTE_433);
    } else if (strcmp(sel, "868") == 0) {
        radio_lora_SetMeshRoute(MESH_ROUTE_868);
    } else if (strcmp(sel, "DUAL") == 0) {
        radio_lora_SetMeshRoute(MESH_ROUTE_DUAL);
    } else {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_led(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    (void)target;
    if (argc == 0U) {
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_str(&b, "+LED:");
        at_buf_u32(&b, board_io_GetLed() ? 1U : 0U);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    board_io_SetLed(args[0].flag);
    at_reply_ok(reply, size);
    return true;
}

/* ---------------- Per-LoRa handlers (433 / 868 / ALL) ---------------- */

static bool at_cmd_pwr(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    if (argc == 0U) {
        at_buf_t b;
        at_buf_init(&b, reply, size);
        if (target == AT_TARGET_ALL) {
            radio_state_t r433;
            radio_state_t r868;
            radio_lora_GetState(RADIO_433, &r433);
            radio_lora_GetState(RADIO_868, &r868);
            at_buf_str(&b, "+ALLPWR:");
            at_buf_u32(&b, r433.powered ? 1U : 0U);
            at_buf_ch(&b, ',');
            at_buf_u32(&b, r868.powered ? 1U : 0U);
        } else {
            radio_state_t st;
            radio_lora_GetState(at_target_radio(target), &st);
            at_buf_ch(&b, '+');
            at_buf_str(&b, at_target_tag(target));
            at_buf_str(&b, "PWR:");
            at_buf_u32(&b, st.powered ? 1U : 0U);
        }
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }

    bool enable = args[0].flag;
    board_io_status_t st = IO_OK;
    if ((target == AT_TARGET_433) || (target == AT_TARGET_ALL)) {
        st = radio_spi_SetPower(RADIO_433, enable);
        if ((st == IO_OK) && enable) {
            st = radio_lora_StartRx(RADIO_433);
        }
    }
    if ((st == IO_OK) && ((target == AT_TARGET_868) || (target == AT_TARGET_ALL))) {
        st = radio_spi_SetPower(RADIO_868, enable);
        if ((st == IO_OK) && enable) {
            st = radio_lora_StartRx(RADIO_868);
        }
    }
    if (st != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_rst(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    (void)args;
    (void)argc;
    board_io_status_t st = IO_OK;
    if ((target == AT_TARGET_433) || (target == AT_TARGET_ALL)) {
        st = radio_lora_Configure(RADIO_433);
        if (st == IO_OK) {
            st = radio_lora_StartRx(RADIO_433);
        }
    }
    if ((st == IO_OK) && ((target == AT_TARGET_868) || (target == AT_TARGET_ALL))) {
        st = radio_lora_Configure(RADIO_868);
        if (st == IO_OK) {
            st = radio_lora_StartRx(RADIO_868);
        }
    }
    if (st != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_mode(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    if (argc == 0U) {
        at_buf_t b;
        at_buf_init(&b, reply, size);
        if (target == AT_TARGET_ALL) {
            radio_state_t r433;
            radio_state_t r868;
            radio_lora_GetState(RADIO_433, &r433);
            radio_lora_GetState(RADIO_868, &r868);
            at_buf_str(&b, "+ALLMODE:");
            at_buf_str(&b, at_mode_name(r433.mode));
            at_buf_ch(&b, ',');
            at_buf_str(&b, at_mode_name(r868.mode));
        } else {
            radio_state_t st;
            radio_lora_GetState(at_target_radio(target), &st);
            at_buf_ch(&b, '+');
            at_buf_str(&b, at_target_tag(target));
            at_buf_str(&b, "MODE:");
            at_buf_str(&b, at_mode_name(st.mode));
        }
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }

    const char *mode_s = args[0].str;
    bool set_rx = (strcmp(mode_s, "RX") == 0);
    bool set_stby = (strcmp(mode_s, "STBY") == 0) || (strcmp(mode_s, "IDLE") == 0);
    if ((!set_rx) && (!set_stby)) {
        return false;
    }

    board_io_status_t st = IO_OK;
    if ((target == AT_TARGET_433) || (target == AT_TARGET_ALL)) {
        st = set_rx ? radio_lora_StartRx(RADIO_433) : radio_lora_SetStandby(RADIO_433);
    }
    if ((st == IO_OK) && ((target == AT_TARGET_868) || (target == AT_TARGET_ALL))) {
        st = set_rx ? radio_lora_StartRx(RADIO_868) : radio_lora_SetStandby(RADIO_868);
    }
    if (st != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_freq(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    radio_id_t r = at_target_radio(target);
    if (argc == 0U) {
        radio_state_t st;
        radio_lora_GetState(r, &st);
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "FREQ:");
        at_buf_u32(&b, st.cfg.freq_hz);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if (radio_lora_SetFrequency(r, args[0].u32) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_cfg(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    radio_id_t r = at_target_radio(target);
    if (argc == 0U) {
        radio_state_t st;
        radio_lora_GetState(r, &st);
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "CFG:SF=");
        at_buf_u32(&b, st.cfg.sf);
        at_buf_str(&b, ",BW=");
        at_buf_u32(&b, st.cfg.bw_khz);
        at_buf_str(&b, ",CR=");
        at_buf_u32(&b, st.cfg.cr);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if ((argc != 3U) || (args[0].u32 > 12U) || (args[1].u32 > 500U) || (args[2].u32 > 8U)) {
        return false;
    }
    if (radio_lora_SetModulation(r, (uint8_t)args[0].u32,
                                 (uint16_t)args[1].u32,
                                 (uint8_t)args[2].u32) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_pkt(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    radio_id_t r = at_target_radio(target);
    if (argc == 0U) {
        radio_state_t st;
        radio_lora_GetState(r, &st);
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "PKT:PRE=");
        at_buf_u32(&b, st.cfg.preamble_len);
        at_buf_str(&b, ",CRC=");
        at_buf_u32(&b, st.cfg.crc_on ? 1U : 0U);
        at_buf_str(&b, ",IQ=");
        at_buf_u32(&b, st.cfg.iq_invert ? 1U : 0U);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if ((argc != 3U) || (args[0].u32 < 4U) || (args[0].u32 > 65535U)) {
        return false;
    }
    if (radio_lora_SetPacketConfig(r, (uint16_t)args[0].u32,
                                   args[1].flag, args[2].flag) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_sync(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    radio_id_t r = at_target_radio(target);
    if (argc == 0U) {
        radio_state_t st;
        radio_lora_GetState(r, &st);
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "SYNC:0x");
        at_buf_hex(&b, st.cfg.sync_word, 4U);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if (args[0].u32 > 0xFFFFU) {
        return false;
    }
    if (radio_lora_SetSyncWord(r, (uint16_t)args[0].u32) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_txp(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    radio_id_t r = at_target_radio(target);
    if (argc == 0U) {
        radio_state_t st;
        radio_lora_GetState(r, &st);
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "TXP:");
        at_buf_i32(&b, st.cfg.tx_power_dbm);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if ((args[0].i32 < -9) || (args[0].i32 > 22)) {
        return false;
    }
    if (radio_lora_SetTxPower(r, (int8_t)args[0].i32) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_send(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)argc;
    uint16_t hlen = args[0].str_len;
    if ((hlen == 0U) || ((hlen & 1U) != 0U) || ((hlen / 2U) > 40U)) {
        return false;
    }
    uint8_t payload[40];
    uint8_t plen = (uint8_t)(hlen / 2U);
    for (uint8_t i = 0U; i < plen; ++i) {
        uint8_t hi = 0U;
        uint8_t lo = 0U;
        if ((!at_hex_nibble(args[0].str[(uint16_t)i * 2U], &hi)) ||
            (!at_hex_nibble(args[0].str[((uint16_t)i * 2U) + 1U], &lo))) {
            return false;
        }
        payload[i] = (uint8_t)((hi << 4U) | lo);
    }

    if (radio_lora_StartTx(at_target_radio(target), payload, plen) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_reg(at_target_t target, const at_arg_t *args, uint8_t argc,
                       char *reply, size_t size)
{
    if (args[0].u32 > 0xFFFFU) {
        return false;
    }
    radio_id_t r = at_target_radio(target);
    uint16_t addr = (uint16_t)args[0].u32;

    if (argc == 1U) {
        uint8_t val = 0U;
        if (radio_spi_ReadRegisters(r, addr, &val, 1U) != IO_OK) {
            return false;
        }
        at_buf_t b;
        at_buf_init(&b, reply, size);
        at_buf_ch(&b, '+');
        at_buf_str(&b, at_target_tag(target));
        at_buf_str(&b, "REG:0x");
        at_buf_hex(&b, addr, 4U);
        at_buf_str(&b, ",0x");
        at_buf_hex(&b, val, 2U);
        at_buf_str(&b, "\r\nOK\r\n");
        return true;
    }
    if (args[1].u32 > 0xFFU) {
        return false;
    }
    uint8_t wval = (uint8_t)args[1].u32;
    if (radio_spi_WriteRegisters(r, addr, &wval, 1U) != IO_OK) {
        return false;
    }
    at_reply_ok(reply, size);
    return true;
}

static bool at_cmd_stat(at_target_t target, const at_arg_t *args, uint8_t argc,
                        char *reply, size_t size)
{
    (void)args;
    (void)argc;
    at_buf_t b;
    at_buf_init(&b, reply, size);

    if (target == AT_TARGET_ALL) {
        radio_state_t r433;
        radio_state_t r868;
        radio_lora_GetState(RADIO_433, &r433);
        radio_lora_GetState(RADIO_868, &r868);
        at_buf_str(&b, "+ALLSTAT:433=");
        at_buf_str(&b, at_mode_name(r433.mode));
        at_buf_str(&b, "(TX=");
        at_buf_u32(&b, r433.tx_count);
        at_buf_str(&b, ",RX=");
        at_buf_u32(&b, r433.rx_count);
        at_buf_str(&b, "),868=");
        at_buf_str(&b, at_mode_name(r868.mode));
        at_buf_str(&b, "(TX=");
        at_buf_u32(&b, r868.tx_count);
        at_buf_str(&b, ",RX=");
        at_buf_u32(&b, r868.rx_count);
        at_buf_str(&b, ")\r\nOK\r\n");
        return true;
    }

    radio_state_t st;
    radio_lora_GetState(at_target_radio(target), &st);
    at_buf_ch(&b, '+');
    at_buf_str(&b, at_target_tag(target));
    at_buf_str(&b, "STAT:");
    at_buf_str(&b, at_mode_name(st.mode));
    at_buf_str(&b, ",F=");
    at_buf_u32(&b, st.cfg.freq_hz);
    at_buf_str(&b, ",SF=");
    at_buf_u32(&b, st.cfg.sf);
    at_buf_str(&b, ",BW=");
    at_buf_u32(&b, st.cfg.bw_khz);
    at_buf_str(&b, ",P=");
    at_buf_i32(&b, st.cfg.tx_power_dbm);
    at_buf_str(&b, ",RSSI=");
    at_buf_i32(&b, st.last_rssi_dbm);
    at_buf_str(&b, ",SNR=");
    at_buf_i32(&b, st.last_snr_db);
    at_buf_str(&b, ",TX=");
    at_buf_u32(&b, st.tx_count);
    at_buf_str(&b, ",RX=");
    at_buf_u32(&b, st.rx_count);
    at_buf_str(&b, "\r\nOK\r\n");
    return true;
}

/* ---------------- Table-Driven AT Command Registry ----------------
 * { cmd, target, min_params, max_params, { param_types[] }, handler }
 */
static const at_cmd_entry_t at_cmd_table[] = {
    /* System / Control */
    { "AT",          AT_TARGET_SYS, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_ping },
    { "AT+VER",      AT_TARGET_SYS, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_ver  },
    { "AT+HELP",     AT_TARGET_SYS, 0U, 1U, { AT_PARAM_STR,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_help },
    { "AT+SYS",      AT_TARGET_SYS, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_sys  },
    { "AT+COEX",     AT_TARGET_SYS, 0U, 1U, { AT_PARAM_BOOL, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_coex },
    { "AT+MESH",     AT_TARGET_SYS, 0U, 1U, { AT_PARAM_STR,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_mesh },
    { "AT+LED",      AT_TARGET_SYS, 0U, 1U, { AT_PARAM_BOOL, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_led  },

    /* LoRa 433 MHz (SX1268 / E22-400M22S) */
    { "AT+433PWR",   AT_TARGET_433, 0U, 1U, { AT_PARAM_BOOL, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_pwr  },
    { "AT+433RST",   AT_TARGET_433, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_rst  },
    { "AT+433MODE",  AT_TARGET_433, 0U, 1U, { AT_PARAM_STR,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_mode },
    { "AT+433FREQ",  AT_TARGET_433, 0U, 1U, { AT_PARAM_UINT, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_freq },
    { "AT+433CFG",   AT_TARGET_433, 0U, 3U, { AT_PARAM_UINT, AT_PARAM_UINT, AT_PARAM_UINT }, at_cmd_cfg  },
    { "AT+433PKT",   AT_TARGET_433, 0U, 3U, { AT_PARAM_UINT, AT_PARAM_BOOL, AT_PARAM_BOOL }, at_cmd_pkt  },
    { "AT+433SYNC",  AT_TARGET_433, 0U, 1U, { AT_PARAM_HEX,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_sync },
    { "AT+433TXP",   AT_TARGET_433, 0U, 1U, { AT_PARAM_INT,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_txp  },
    { "AT+433SEND",  AT_TARGET_433, 1U, 1U, { AT_PARAM_HEX,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_send },
    { "AT+433STAT",  AT_TARGET_433, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_stat },
    { "AT+433REG",   AT_TARGET_433, 1U, 2U, { AT_PARAM_HEX,  AT_PARAM_HEX,  AT_PARAM_NONE }, at_cmd_reg  },

    /* LoRa 868 MHz (SX1262 / E22-900M22S) */
    { "AT+868PWR",   AT_TARGET_868, 0U, 1U, { AT_PARAM_BOOL, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_pwr  },
    { "AT+868RST",   AT_TARGET_868, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_rst  },
    { "AT+868MODE",  AT_TARGET_868, 0U, 1U, { AT_PARAM_STR,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_mode },
    { "AT+868FREQ",  AT_TARGET_868, 0U, 1U, { AT_PARAM_UINT, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_freq },
    { "AT+868CFG",   AT_TARGET_868, 0U, 3U, { AT_PARAM_UINT, AT_PARAM_UINT, AT_PARAM_UINT }, at_cmd_cfg  },
    { "AT+868PKT",   AT_TARGET_868, 0U, 3U, { AT_PARAM_UINT, AT_PARAM_BOOL, AT_PARAM_BOOL }, at_cmd_pkt  },
    { "AT+868SYNC",  AT_TARGET_868, 0U, 1U, { AT_PARAM_HEX,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_sync },
    { "AT+868TXP",   AT_TARGET_868, 0U, 1U, { AT_PARAM_INT,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_txp  },
    { "AT+868SEND",  AT_TARGET_868, 1U, 1U, { AT_PARAM_HEX,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_send },
    { "AT+868STAT",  AT_TARGET_868, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_stat },
    { "AT+868REG",   AT_TARGET_868, 1U, 2U, { AT_PARAM_HEX,  AT_PARAM_HEX,  AT_PARAM_NONE }, at_cmd_reg  },

    /* Dual-Band Combined Controls */
    { "AT+ALLPWR",   AT_TARGET_ALL, 0U, 1U, { AT_PARAM_BOOL, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_pwr  },
    { "AT+ALLRST",   AT_TARGET_ALL, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_rst  },
    { "AT+ALLMODE",  AT_TARGET_ALL, 0U, 1U, { AT_PARAM_STR,  AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_mode },
    { "AT+ALLSTAT",  AT_TARGET_ALL, 0U, 0U, { AT_PARAM_NONE, AT_PARAM_NONE, AT_PARAM_NONE }, at_cmd_stat }
};

static size_t at_cmd_table_count(void)
{
    return sizeof(at_cmd_table) / sizeof(at_cmd_table[0]);
}

/* ---------------- Generic table dispatcher ---------------- */

static const char *at_execute(at_parser_t *parser)
{
    char *line = parser->line;
    char *eq = strchr(line, '=');
    char *param_str = NULL;
    if (eq != NULL) {
        *eq = '\0';
        param_str = &eq[1];
    } else {
        /* Support optional '?' query suffix (e.g. AT+433FREQ?) */
        size_t llen = strlen(line);
        if ((llen > 0U) && (line[llen - 1U] == '?')) {
            line[llen - 1U] = '\0';
        }
    }

    const at_cmd_entry_t *entry = NULL;
    size_t count = at_cmd_table_count();
    for (size_t i = 0U; i < count; ++i) {
        if (strcmp(line, at_cmd_table[i].cmd) == 0) {
            entry = &at_cmd_table[i];
            break;
        }
    }
    if (entry == NULL) {
        return "ERROR\r\n";
    }

    const char *tokens[AT_MAX_PARAMS];
    uint8_t argc = 0U;
    if (param_str != NULL) {
        if (param_str[0] == '\0') {
            return "ERROR\r\n";
        }
        char *cursor = param_str;
        while (cursor != NULL) {
            if (argc >= AT_MAX_PARAMS) {
                return "ERROR\r\n";
            }
            char *comma = strchr(cursor, ',');
            if (comma != NULL) {
                *comma = '\0';
            }
            tokens[argc] = cursor;
            argc++;
            cursor = (comma != NULL) ? &comma[1] : NULL;
        }
    }

    if ((argc < entry->min_params) || (argc > entry->max_params)) {
        return "ERROR\r\n";
    }

    at_arg_t args[AT_MAX_PARAMS];
    for (uint8_t i = 0U; i < argc; ++i) {
        if (!at_parse_arg(entry->param_types[i], tokens[i], &args[i])) {
            return "ERROR\r\n";
        }
    }

    parser->reply[0] = '\0';
    if (!entry->handler(entry->target, args, argc, parser->reply, sizeof(parser->reply))) {
        return "ERROR\r\n";
    }
    return parser->reply;
}

const char *at_Feed(at_parser_t *parser, uint8_t byte)
{
    if ((byte == (uint8_t)'\r') || (byte == (uint8_t)'\n')) {
        const char *response = NULL;
        if (parser->discarded) {
            response = "ERROR\r\n";
        } else if (parser->length != 0U) {
            parser->line[parser->length] = '\0';
            response = at_execute(parser);
        } else {
            /* Ignore empty CR/LF pairs. */
        }
        parser->length = 0U;
        parser->discarded = false;
        return response;
    }
    if (parser->discarded) {
        return NULL;
    }
    if ((parser->length == AT_MAX_LINE) || (byte < 0x20U) || (byte > 0x7EU)) {
        at_DiscardLine(parser);
        return NULL;
    }
    if ((byte >= (uint8_t)'a') && (byte <= (uint8_t)'z')) {
        byte = (uint8_t)(byte - (uint8_t)'a' + (uint8_t)'A');
    }
    parser->line[parser->length] = (char)byte;
    parser->length++;
    return NULL;
}

void at_DiscardLine(at_parser_t *parser)
{
    parser->length = 0U;
    parser->discarded = true;
}
