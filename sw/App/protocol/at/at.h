#ifndef AT_H
#define AT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AT_MAX_LINE       96U
#define AT_MAX_PARAMS     3U
#define AT_MAX_REPLY      128U

typedef enum {
    AT_PARAM_NONE = 0,
    AT_PARAM_UINT,
    AT_PARAM_INT,
    AT_PARAM_BOOL,
    AT_PARAM_HEX,
    AT_PARAM_STR
} at_param_type_t;

typedef enum {
    AT_TARGET_SYS = 0,
    AT_TARGET_433,
    AT_TARGET_868,
    AT_TARGET_ALL
} at_target_t;

typedef struct {
    at_param_type_t type;
    uint32_t u32;
    int32_t i32;
    bool flag;
    const char *str;
    uint16_t str_len;
} at_arg_t;

typedef bool (*at_cmd_fn_t)(at_target_t target, const at_arg_t *args, uint8_t argc,
                            char *reply, size_t reply_size);

typedef struct {
    const char *cmd;
    at_target_t target;
    uint8_t min_params;
    uint8_t max_params;
    at_param_type_t param_types[AT_MAX_PARAMS];
    at_cmd_fn_t handler;
} at_cmd_entry_t;

typedef struct {
    char line[AT_MAX_LINE + 1U];
    char reply[AT_MAX_REPLY];
    uint8_t length;
    bool discarded;
} at_parser_t;

/* Initialize with {0}. Feed ASCII bytes from thread context. Returns a
 * complete response (including CRLF), or NULL while awaiting a line ending. */
const char *at_Feed(at_parser_t *parser, uint8_t byte);
void at_DiscardLine(at_parser_t *parser);

#endif
