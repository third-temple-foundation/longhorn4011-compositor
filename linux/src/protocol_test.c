#include "lh_client.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void protocol_test_child(void)
{
    LhClient client;
    uint32_t x, y;
    int seals;
    LhProtocolEvent event;

    if (lh_client_connect(&client) != 0)
        _exit(10);
    if (lh_client_window_create(&client, 2, 3, 8, 6) != 0)
        _exit(11);
    if (lh_client_set_title(&client, "Protocol Self Test") != 0)
        _exit(19);
    if (lh_client_set_opacity(&client, 192) != 0 ||
        lh_client_set_opacity(&client, 256) != -1)
        _exit(21);
    if (lh_client_set_pixel_format(&client, LH_PIXEL_FORMAT_ARGB32) != 0 ||
        lh_client_set_pixel_format(&client, 3) != -1)
        _exit(22);

    seals = fcntl(client.memfd, F_GET_SEALS);
    if (seals < 0 ||
        (seals & (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL)) !=
            (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL))
        _exit(12);
    if (ftruncate(client.memfd, 0) == 0)
        _exit(13);

    for (y = 0; y < client.height; ++y)
        for (x = 0; x < client.width; ++x)
            client.pixels[(size_t)y * client.width + x] =
                UINT32_C(0x00123456);
    if (lh_client_present(&client,
                          (LhRect){0, 0, client.width, client.height}) != 0)
        _exit(14);
    if (lh_client_poll_event(&client, &event, 1000) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_FOCUS || event.value != 1)
        _exit(15);
    if (lh_client_poll_event(&client, &event, 1000) != 1 ||
        event.kind != LH_INPUT_KEY || event.code != KEY_A ||
        event.value != 1 || event.time_us != 123)
        _exit(16);
    if (lh_client_poll_event(&client, &event, 1000) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_TEXT || event.code != 'a' ||
        event.value != 1)
        _exit(23);
    if (lh_client_poll_event(&client, &event, 1000) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_TEXT ||
        event.code != UINT32_C(0x1f600) || event.value != 1)
        _exit(24);
    if (lh_client_move(&client, 4, 5) != 0)
        _exit(17);
    if (lh_client_poll_event(&client, &event, 1500) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_CLOSE || event.value != 1)
        _exit(18);
    if (lh_client_window_destroy(&client) != 0)
        _exit(20);
    lh_client_close(&client);
    _exit(0);
}

int lh_protocol_self_test(void)
{
    char runtime_dir[] = "/tmp/lh-protocol-test-XXXXXX";
    char *old_runtime = NULL;
    const char *old_value = getenv("XDG_RUNTIME_DIR");
    LhProtocolServer server;
    LhProtocolServer duplicate;
    LhCompositor compositor;
    pid_t child = -1;
    int status = 0;
    int child_done = 0;
    int saw_create = 0;
    int saw_present = 0;
    int saw_move = 0;
    int sent_input = 0;
    int sent_text = 0;
    int sent_close = 0;
    int saw_title = 0;
    int saw_opacity = 0;
    int saw_pixel_format = 0;
    int result = 1;
    unsigned int attempt;

    memset(&compositor, 0, sizeof(compositor));
    lh_protocol_server_init(&server);
    lh_protocol_server_init(&duplicate);
    if (old_value) {
        old_runtime = strdup(old_value);
        if (!old_runtime)
            return 1;
    }
    if (!mkdtemp(runtime_dir) || chmod(runtime_dir, 0700) != 0)
        goto done;
    if (setenv("XDG_RUNTIME_DIR", runtime_dir, 1) != 0)
        goto done;
    if (lh_compositor_init(&compositor, 32, 24,
                           UINT32_C(0x00000000)) != 0)
        goto done;
    if (lh_protocol_server_open(&server) != 0)
        goto done;
    errno = 0;
    if (lh_protocol_server_open(&duplicate) == 0 ||
        errno != EADDRINUSE)
        goto done;
    lh_protocol_server_close(&duplicate, &compositor);

    child = fork();
    if (child < 0)
        goto done;
    if (child == 0) {
        close(server.fd);
        protocol_test_child();
    }

    for (attempt = 0; attempt < 2000; ++attempt) {
        struct timespec delay = {0, 1000000L};
        int32_t x, y;
        uint32_t width, height;

        if (lh_protocol_server_dispatch(&server, &compositor) < 0)
            goto done;
        if (compositor.window_count == 1) {
            uint32_t id = compositor.windows[0].id;
            LhSurface *surface = lh_compositor_window_surface(&compositor, id);
            if (lh_compositor_window_get_geometry(&compositor, id,
                                                  &x, &y, &width,
                                                  &height) == 0) {
                if (x == 2 && y == 3 && width == 8 && height == 6)
                    saw_create = 1;
                if (x == 4 && y == 5) {
                    saw_move = 1;
                    if (!sent_close) {
                        if (lh_protocol_server_request_close(
                                &server, &compositor, id) != 0)
                            goto done;
                        sent_close = 1;
                    }
                }
            }
            if (strcmp(compositor.windows[0].title,
                       "Protocol Self Test") == 0)
                saw_title = 1;
            if (compositor.windows[0].opacity == 192)
                saw_opacity = 1;
            if (compositor.windows[0].pixel_format ==
                LH_PIXEL_FORMAT_ARGB32)
                saw_pixel_format = 1;
            if (surface && surface->pixels[0] == UINT32_C(0x00123456)) {
                LhInputEvent event = {
                    .kind = LH_INPUT_KEY,
                    .code = KEY_A,
                    .value = 1,
                    .time_us = 123
                };
                saw_present = 1;
                if (!sent_input) {
                    errno = 0;
                    if (lh_protocol_server_send_text(&server, &compositor,
                                                     UINT32_C(0xd800)) != -1 ||
                        errno != EINVAL)
                        goto done;
                    if (lh_protocol_server_send_input(&server, &compositor,
                                                      &event, 5, 6) != 0 ||
                        lh_protocol_server_send_text(&server, &compositor,
                                                     'a') != 0 ||
                        lh_protocol_server_send_text(&server, &compositor,
                                                     UINT32_C(0x1f600)) != 0)
                        goto done;
                    sent_input = 1;
                    sent_text = 1;
                }
            }
        }
        if (waitpid(child, &status, WNOHANG) == child) {
            child_done = 1;
            break;
        }
        (void)nanosleep(&delay, NULL);
    }

    if (!child_done) {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, &status, 0);
        child = -1;
        goto done;
    }
    child = -1;
    for (attempt = 0; attempt < 100 && compositor.window_count; ++attempt) {
        struct timespec delay = {0, 1000000L};
        if (lh_protocol_server_dispatch(&server, &compositor) < 0)
            goto done;
        (void)nanosleep(&delay, NULL);
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
        !saw_create || !saw_present || !saw_move || !sent_input ||
        !sent_text || !sent_close || !saw_title || !saw_opacity ||
        !saw_pixel_format || compositor.window_count != 0)
        goto done;

    lh_protocol_server_close(&server, &compositor);
    lh_protocol_server_init(&server);
    {
        struct sockaddr_un address;
        int stale_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
        if (stale_fd < 0)
            goto done;
        memset(&address, 0, sizeof(address));
        address.sun_family = AF_UNIX;
        if (snprintf(address.sun_path, sizeof(address.sun_path),
                     "%s/longhorn4011.sock", runtime_dir) >=
            (int)sizeof(address.sun_path)) {
            close(stale_fd);
            goto done;
        }
        if (bind(stale_fd, (struct sockaddr *)&address,
                 sizeof(address)) != 0) {
            close(stale_fd);
            goto done;
        }
        close(stale_fd);
    }
    if (lh_protocol_server_open(&server) != 0)
        goto done;
    result = 0;

done:
    if (child > 0) {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, NULL, 0);
    }
    lh_protocol_server_close(&server, &compositor);
    lh_compositor_destroy(&compositor);
    if (old_runtime)
        (void)setenv("XDG_RUNTIME_DIR", old_runtime, 1);
    else
        (void)unsetenv("XDG_RUNTIME_DIR");
    free(old_runtime);
    (void)rmdir(runtime_dir);
    return result;
}
