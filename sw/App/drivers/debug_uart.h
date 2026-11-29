#ifndef DEBUG_UART_H
#define DEBUG_UART_H

#include "board_io.h"
#include <stdarg.h>

/* Thread context. Formats at most BOARD_UART_MAX_MESSAGE bytes for the LOG
 * queue. A nonnegative return is the length before truncation, like snprintf.
 * Returns a negative value if formatting or queue insertion fails.
 * No line ending is appended. Keep this call out of interrupt handlers. */
int debug_uart_VPrintf(const char *format, va_list args);
int debug_uart_Printf(const char *format, ...) __attribute__((format(printf, 1, 2)));

#endif
