#include "lh_client.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

int main(void)
{
    LhClient client;
    uint32_t x, y;
    int ch;

    if (lh_client_connect(&client) != 0) {
        perror("connect to Longhorn compositor");
        return 1;
    }
    if (lh_client_window_create(&client, 64, 64, 480, 270) != 0) {
        perror("create demo surface");
        lh_client_close(&client);
        return 1;
    }

    for (y = 0; y < client.height; ++y) {
        for (x = 0; x < client.width; ++x) {
            uint32_t red = 24u + (x * 72u) / client.width;
            uint32_t green = 40u + (y * 96u) / client.height;
            uint32_t blue = 72u + ((x + y) * 80u) /
                                      (client.width + client.height);
            client.pixels[(size_t)y * client.width + x] =
                (red << 16) | (green << 8) | blue;
        }
    }

    if (lh_client_present(&client,
                          (LhRect){0, 0, client.width, client.height}) != 0) {
        perror("present demo surface");
        lh_client_close(&client);
        return 1;
    }

    printf("LH_DEMO_WINDOW=%u\n", client.window_id);
    puts("press ENTER to close the native application window");
    do {
        ch = getchar();
    } while (ch != '\n' && ch != EOF);

    if (lh_client_window_destroy(&client) != 0) {
        perror("destroy demo surface");
        lh_client_close(&client);
        return 1;
    }
    lh_client_close(&client);
    return 0;
}
