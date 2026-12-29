#ifndef LH_CLIENT_H
#define LH_CLIENT_H

#include "lh_protocol.h"

#define LH_CLIPBOARD_MIME_SIZE 128u
#define LH_CLIPBOARD_MAX_FORMATS 8u

typedef struct LhClipboardData {
    const char *mime_type;
    const void *data;
    size_t length;
} LhClipboardData;

typedef struct LhClipboardFormat {
    char mime_type[LH_CLIPBOARD_MIME_SIZE];
    uint64_t offset;
    uint64_t length;
} LhClipboardFormat;

typedef struct LhClipboardOffer {
    int fd;
    uint64_t data_size;
    size_t format_count;
    LhClipboardFormat formats[LH_CLIPBOARD_MAX_FORMATS];
} LhClipboardOffer;

typedef struct LhClient {
    int fd;
    int memfd;
    uint32_t window_id;
    uint32_t width;
    uint32_t height;
    size_t map_size;
    uint32_t *pixels;
    LhProtocolEvent events[64];
    size_t event_head;
    size_t event_count;
} LhClient;

int lh_client_transport_self_test(void);
int lh_client_connect(LhClient *client);
int lh_client_window_create(LhClient *client, int32_t x, int32_t y,
                            uint32_t width, uint32_t height);
int lh_client_present(LhClient *client, LhRect damage);
int lh_client_set_title(LhClient *client, const char *title);
int lh_client_set_opacity(LhClient *client, uint32_t opacity);
int lh_client_set_pixel_format(LhClient *client, uint32_t format);
int lh_client_move(LhClient *client, int32_t x, int32_t y);
int lh_client_window_resize(LhClient *client, int32_t x, int32_t y,
                            uint32_t width, uint32_t height);
/* Clipboard text is UTF-8. Get returns ENOSPC and the required byte count
   when capacity cannot hold the complete text plus its trailing NUL. */
int lh_client_clipboard_set(LhClient *client, const char *text,
                            size_t length);
int lh_client_clipboard_get(LhClient *client, char *buffer,
                            size_t capacity, size_t *length);
int lh_client_clipboard_offer_set(LhClient *client,
                                 const LhClipboardData *formats,
                                 size_t format_count);
int lh_client_clipboard_offer_get(LhClient *client,
                                 LhClipboardOffer *offer);
int lh_client_clipboard_offer_read(const LhClipboardOffer *offer,
                                  const char *mime_type, void *buffer,
                                  size_t capacity, size_t *length);
void lh_client_clipboard_offer_close(LhClipboardOffer *offer);
int lh_client_poll_event(LhClient *client, LhProtocolEvent *event,
                         int timeout_ms);
int lh_client_window_destroy(LhClient *client);
void lh_client_close(LhClient *client);

#endif
