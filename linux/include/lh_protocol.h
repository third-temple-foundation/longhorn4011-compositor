#ifndef LH_PROTOCOL_H
#define LH_PROTOCOL_H

#include "lh_compositor.h"
#include "lh_input.h"

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define LH_PROTOCOL_MAGIC UINT32_C(0x4c483431)
#define LH_PROTOCOL_VERSION 6
#define LH_PROTOCOL_MIME_SIZE 128u
#define LH_PROTOCOL_CLIPBOARD_MAX_FORMATS 8u
#define LH_PROTOCOL_CLIPBOARD_MAX_BYTES (16u * 1024u * 1024u)
#define LH_PROTOCOL_TITLE_SIZE LH_COMPOSITOR_TITLE_SIZE
#define LH_PROTOCOL_CLIPBOARD_SIZE 4096u /* includes the trailing NUL */
#define LH_PROTOCOL_MIN_WIDTH 64u
#define LH_PROTOCOL_MIN_HEIGHT 48u
#define LH_PROTOCOL_EVENT_CLOSE UINT32_C(0x101)
#define LH_PROTOCOL_EVENT_TEXT UINT32_C(0x102)
#define LH_PROTOCOL_EVENT_RESIZE UINT32_C(0x103)
#define LH_PROTOCOL_EVENT_CLIPBOARD UINT32_C(0x104)
#define LH_PROTOCOL_MAX_CLIENTS 16
#define LH_PROTOCOL_OUTPUT_QUEUE 32
#define LH_PROTOCOL_EVENT_FOCUS UINT32_C(0x100)
#define LH_PROTOCOL_MAX_SURFACE_BYTES (64u * 1024u * 1024u)
#define LH_PROTOCOL_PATH_SIZE 108

typedef enum LhProtocolType {
    LH_PROTOCOL_CREATE = 1,
    LH_PROTOCOL_PRESENT = 2,
    LH_PROTOCOL_MOVE = 3,
    LH_PROTOCOL_DESTROY = 4,
    LH_PROTOCOL_EVENT = 5,
    LH_PROTOCOL_TITLE = 6,
    LH_PROTOCOL_OPACITY = 7,
    LH_PROTOCOL_PIXEL_FORMAT = 8,
    LH_PROTOCOL_CLIPBOARD_SET = 9,
    LH_PROTOCOL_CLIPBOARD_GET = 10,
    LH_PROTOCOL_RESIZE = 11
} LhProtocolType;

typedef struct LhProtocolClipboardFormat {
    char mime[LH_PROTOCOL_MIME_SIZE];
    uint64_t offset;
    uint64_t length;
} LhProtocolClipboardFormat;

typedef struct LhProtocolMessage {
    uint32_t magic;
    uint32_t version;
    uint32_t type;
    uint32_t window_id;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    LhRect damage;
    int32_t status;
    uint32_t event_kind;
    uint32_t event_code;
    int32_t event_value;
    int64_t event_time_us;
    int32_t pointer_x;
    int32_t pointer_y;
    char title[LH_PROTOCOL_TITLE_SIZE];
    uint32_t opacity;
    uint32_t pixel_format;
    uint32_t clipboard_format_count;
    uint64_t clipboard_data_size;
    LhProtocolClipboardFormat clipboard_formats[LH_PROTOCOL_CLIPBOARD_MAX_FORMATS];
} LhProtocolMessage;

typedef struct LhProtocolEvent {
    uint32_t kind;
    uint32_t code;
    int32_t value;
    int64_t time_us;
    int32_t pointer_x;
    int32_t pointer_y;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
} LhProtocolEvent;

typedef enum LhProtocolResizeAction {
    LH_PROTOCOL_RESIZE_NORMAL = 0,
    LH_PROTOCOL_RESIZE_MAXIMIZE = 1,
    LH_PROTOCOL_RESIZE_RESTORE = 2
} LhProtocolResizeAction;

typedef struct LhProtocolClient {
    int fd;
    int memfd;
    uid_t uid;
    unsigned int disconnect_pending;
    uint32_t window_id;
    uint32_t width;
    uint32_t height;
    size_t map_size;
    const uint32_t *pixels;
    unsigned int resize_pending;
    uint32_t pending_resize_action;
    int32_t pending_x;
    int32_t pending_y;
    uint32_t pending_width;
    uint32_t pending_height;
    LhProtocolMessage output[LH_PROTOCOL_OUTPUT_QUEUE];
    int output_fd[LH_PROTOCOL_OUTPUT_QUEUE];
    size_t output_head;
    size_t output_count;
} LhProtocolClient;

typedef struct LhProtocolServer {
    int fd;
    unsigned int owns_path;
    uint32_t focused_window_id;
    char path[LH_PROTOCOL_PATH_SIZE];
    int clipboard_fd;
    uint64_t clipboard_data_size;
    uint32_t clipboard_format_count;
    LhProtocolClipboardFormat clipboard_formats[LH_PROTOCOL_CLIPBOARD_MAX_FORMATS];
    uint32_t clipboard_generation;
    LhProtocolClient clients[LH_PROTOCOL_MAX_CLIENTS];
} LhProtocolServer;

void lh_protocol_server_init(LhProtocolServer *server);
int lh_protocol_server_open(LhProtocolServer *server);
int lh_protocol_server_dispatch(LhProtocolServer *server,
                                LhCompositor *compositor);
int lh_protocol_server_sync_focus(LhProtocolServer *server,
                                  LhCompositor *compositor);
int lh_protocol_server_send_input(LhProtocolServer *server,
                                  LhCompositor *compositor,
                                  const LhInputEvent *event,
                                  int32_t pointer_x, int32_t pointer_y);
int lh_protocol_server_send_input_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, const LhInputEvent *event,
    int32_t pointer_x, int32_t pointer_y);
int lh_protocol_server_request_close(LhProtocolServer *server,
                                     LhCompositor *compositor,
                                     uint32_t window_id);
int lh_protocol_server_request_resize(LhProtocolServer *server,
                                      LhCompositor *compositor,
                                      uint32_t window_id, int32_t x,
                                      int32_t y, uint32_t width,
                                      uint32_t height);
int lh_protocol_server_request_toggle_maximize(
    LhProtocolServer *server, LhCompositor *compositor, uint32_t window_id,
    int32_t maximize_x, int32_t maximize_y,
    uint32_t maximize_width, uint32_t maximize_height);
int lh_protocol_server_send_text(LhProtocolServer *server,
                                 LhCompositor *compositor,
                                 uint32_t codepoint);
int lh_protocol_server_send_text_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, uint32_t codepoint);
int lh_protocol_self_test(void);
int lh_protocol_queue_self_test(void);
int lh_protocol_overflow_self_test(void);
void lh_protocol_server_close(LhProtocolServer *server,
                              LhCompositor *compositor);

#endif
