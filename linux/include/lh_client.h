#ifndef LH_CLIENT_H
#define LH_CLIENT_H

#include "lh_protocol.h"

typedef struct LhClient {
    int fd;
    int memfd;
    uint32_t window_id;
    uint32_t width;
    uint32_t height;
    size_t map_size;
    uint32_t *pixels;
} LhClient;

int lh_client_connect(LhClient *client);
int lh_client_window_create(LhClient *client, int32_t x, int32_t y,
                            uint32_t width, uint32_t height);
int lh_client_present(LhClient *client, LhRect damage);
int lh_client_move(LhClient *client, int32_t x, int32_t y);
int lh_client_window_destroy(LhClient *client);
void lh_client_close(LhClient *client);

#endif
