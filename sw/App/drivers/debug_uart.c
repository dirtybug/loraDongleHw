#include "debug_uart.h"
#include "stm32g0xx.h"

typedef struct {
    char *buf;
    uint16_t cap;
    uint16_t len;
    int total;
} dbg_out_t;

static void dbg_putc(dbg_out_t *out, char ch)
{
    if (out->len < out->cap) {
        out->buf[out->len] = ch;
        out->len++;
    }
    out->total++;
}

static void dbg_puts(dbg_out_t *out, const char *s)
{
    const char *str = (s != NULL) ? s : "(null)";
    for (uint32_t i = 0U; str[i] != '\0'; ++i) {
        dbg_putc(out, str[i]);
    }
}

static void dbg_put_uint(dbg_out_t *out, uint32_t val, uint32_t base, bool upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[12];
    uint32_t n = 0U;
    if (val == 0U) {
        dbg_putc(out, '0');
        return;
    }
    while (val > 0U) {
        tmp[n] = digits[val % base];
        n++;
        val /= base;
    }
    while (n > 0U) {
        n--;
        dbg_putc(out, tmp[n]);
    }
}

int debug_uart_VPrintf(const char *format, va_list args)
{
    if ((format == NULL) || (__get_IPSR() != 0U) || (__get_PRIMASK() != 0U) ||
        (osKernelGetState() != osKernelRunning)) {
        return -1;
    }

    char buffer[BOARD_UART_MAX_MESSAGE];
    dbg_out_t out = {
        .buf = buffer,
        .cap = BOARD_UART_MAX_MESSAGE,
        .len = 0U,
        .total = 0
    };

    va_list ap;
    va_copy(ap, args);
    for (uint32_t i = 0U; format[i] != '\0'; ++i) {
        if ((format[i] != '%') || (format[i + 1U] == '\0')) {
            dbg_putc(&out, format[i]);
            continue;
        }
        i++;
        switch (format[i]) {
        case '%':
            dbg_putc(&out, '%');
            break;
        case 'c':
            dbg_putc(&out, (char)va_arg(ap, int));
            break;
        case 's':
            dbg_puts(&out, va_arg(ap, const char *));
            break;
        case 'u':
            dbg_put_uint(&out, va_arg(ap, unsigned int), 10U, false);
            break;
        case 'd': {
            int v = va_arg(ap, int);
            if (v < 0) {
                dbg_putc(&out, '-');
                uint32_t mag = (uint32_t)(-(v + 1)) + 1U;
                dbg_put_uint(&out, mag, 10U, false);
            } else {
                dbg_put_uint(&out, (uint32_t)v, 10U, false);
            }
            break;
        }
        case 'x':
            dbg_put_uint(&out, va_arg(ap, unsigned int), 16U, false);
            break;
        case 'X':
            dbg_put_uint(&out, va_arg(ap, unsigned int), 16U, true);
            break;
        default:
            dbg_putc(&out, '%');
            dbg_putc(&out, format[i]);
            break;
        }
    }
    va_end(ap);

    if (out.len == 0U) {
        return 0;
    }
    return (board_io_UartEnqueue(IO_LOG, buffer, out.len) == IO_OK) ? out.total : -1;
}

int debug_uart_Printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = debug_uart_VPrintf(format, args);
    va_end(args);
    return result;
}
