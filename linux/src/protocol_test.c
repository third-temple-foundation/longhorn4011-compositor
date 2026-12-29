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

static int protocol_test_wait_clipboard_event(
    LhClient *client, size_t expected_format_count, uint32_t *generation)
{
    LhProtocolEvent deferred[16];
    LhProtocolEvent event;
    size_t attempts, deferred_count = 0, i;
    int matched = 0;
    int saved_error = ETIMEDOUT;
    size_t capacity = sizeof(client->events) / sizeof(client->events[0]);

    for (attempts = 0; attempts < 16; ++attempts) {
        int rc = lh_client_poll_event(client, &event, 1000);
        if (rc != 1) {
            saved_error = rc == 0 ? ETIMEDOUT : errno;
            break;
        }
        if (event.kind == LH_PROTOCOL_EVENT_CLIPBOARD) {
            if (!event.code || event.value < 0 ||
                (size_t)event.value != expected_format_count) {
                saved_error = EPROTO;
                break;
            }
            if (generation)
                *generation = event.code;
            matched = 1;
            break;
        }
        if (deferred_count == sizeof(deferred) / sizeof(deferred[0])) {
            saved_error = ENOBUFS;
            break;
        }
        deferred[deferred_count++] = event;
    }

    /*
     * Polling for one event must not consume unrelated focus/input events.
     * Put them back at the tail in their original order.
     */
    for (i = 0; i < deferred_count; ++i) {
        size_t tail;
        if (client->event_count >= capacity) {
            errno = ENOBUFS;
            return -1;
        }
        tail = (client->event_head + client->event_count) % capacity;
        client->events[tail] = deferred[i];
        ++client->event_count;
    }
    if (!matched) {
        errno = saved_error;
        return -1;
    }
    return 0;
}

static void protocol_test_child(void)
{
    LhClient client;
    LhClient peer;
    uint32_t x, y;
    int seals;
    LhProtocolEvent event;

    if (lh_client_connect(&client) != 0)
        _exit(10);
    if (lh_client_window_create(&client, 2, 3, 80, 60) != 0) {
        fprintf(stderr, "LOCAL_PROTOCOL_CREATE_FAILED errno=%d (%s)\n",
                errno, strerror(errno));
        _exit(11);
    }
    if (lh_client_connect(&peer) != 0)
        _exit(38);
    if (lh_client_set_title(&client, "Protocol Self Test") != 0)
        _exit(19);
    if (lh_client_set_opacity(&client, 192) != 0 ||
        lh_client_set_opacity(&client, 256) != -1)
        _exit(21);
    if (lh_client_set_pixel_format(&client, LH_PIXEL_FORMAT_ARGB32) != 0 ||
        lh_client_set_pixel_format(&client, 3) != -1)
        _exit(22);

    {
        static const char local_text[] =
            "Longhorn clipboard: Thai \xe0\xb8\x97\xe0\xb8\xb4\xe0\xb8\xa7 "
            "\xf0\x9f\x8c\x8c";
        static const char shared_text[] = "shared across local clients";
        static const char invalid_utf8[] = {(char)0xc0, (char)0xaf};
        static const char embedded_nul[] = {'a', '\0', 'b'};
        char readback[LH_PROTOCOL_CLIPBOARD_SIZE];
        char short_buffer[4];
        char maximum_text[LH_PROTOCOL_CLIPBOARD_SIZE];
        size_t text_length = 0;
        uint32_t first_generation = 0;
        uint32_t second_generation = 0;
        int clipboard_rc;

        readback[0] = (char)0xa5;
        errno = 0;
        clipboard_rc = lh_client_clipboard_get(
            &peer, readback, sizeof(readback), &text_length);
        if (clipboard_rc != 0 || text_length != 0 || readback[0] != '\0') {
            fprintf(stderr,
                    "LOCAL_PROTOCOL_EMPTY_CLIPBOARD_FAILED rc=%d errno=%d (%s) length=%zu first=%u fd=%d window=%u\n",
                    clipboard_rc, errno, strerror(errno), text_length,
                    (unsigned char)readback[0], peer.fd, peer.window_id);
            _exit(39);
        }

        if (lh_client_clipboard_set(&client, local_text,
                                    sizeof(local_text) - 1) != 0 ||
            lh_client_clipboard_get(&client, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(local_text) - 1 ||
            memcmp(readback, local_text, text_length + 1) != 0 ||
            protocol_test_wait_clipboard_event(
                &peer, 1, &first_generation) != 0 ||
            lh_client_clipboard_get(&peer, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(local_text) - 1 ||
            memcmp(readback, local_text, text_length + 1) != 0)
            _exit(25);

        errno = 0;
        if (lh_client_clipboard_get(&client, short_buffer,
                                    sizeof(short_buffer), &text_length) != -1 ||
            errno != ENOSPC || text_length != sizeof(local_text) - 1 ||
            short_buffer[0] != '\0')
            _exit(26);

        errno = 0;
        if (lh_client_clipboard_set(&client, invalid_utf8,
                                    sizeof(invalid_utf8)) != -1 ||
            errno != EILSEQ ||
            lh_client_clipboard_get(&client, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(local_text) - 1 ||
            memcmp(readback, local_text, text_length + 1) != 0 ||
            lh_client_poll_event(&peer, &event, 0) != 0)
            _exit(27);
        errno = 0;
        if (lh_client_clipboard_set(&client, embedded_nul,
                                    sizeof(embedded_nul)) != -1 ||
            errno != EINVAL)
            _exit(28);

        memset(maximum_text, 'x', sizeof(maximum_text));
        if (lh_client_clipboard_set(&client, maximum_text,
                                    sizeof(maximum_text) - 1) != 0 ||
            lh_client_clipboard_get(&client, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(maximum_text) - 1 ||
            readback[text_length] != '\0' ||
            memcmp(readback, maximum_text, text_length) != 0 ||
            protocol_test_wait_clipboard_event(
                &peer, 1, &second_generation) != 0 ||
            second_generation == first_generation)
            _exit(29);
        if (lh_client_clipboard_get(&peer, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(maximum_text) - 1 ||
            memcmp(readback, maximum_text, text_length) != 0)
            _exit(40);
        errno = 0;
        if (lh_client_clipboard_set(&client, maximum_text,
                                    sizeof(maximum_text)) != -1 ||
            errno != E2BIG ||
            lh_client_poll_event(&peer, &event, 0) != 0)
            _exit(30);

        if (lh_client_clipboard_set(&peer, shared_text,
                                    sizeof(shared_text) - 1) != 0 ||
            protocol_test_wait_clipboard_event(
                &client, 1, &first_generation) != 0 ||
            first_generation == second_generation ||
            lh_client_clipboard_get(&client, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != sizeof(shared_text) - 1 ||
            memcmp(readback, shared_text, text_length + 1) != 0)
            _exit(31);
        if (lh_client_clipboard_set(&peer, NULL, 0) != 0 ||
            protocol_test_wait_clipboard_event(&client, 1,
                                                &second_generation) != 0 ||
            second_generation == first_generation ||
            lh_client_clipboard_get(&client, readback, sizeof(readback),
                                    &text_length) != 0 ||
            text_length != 0 || readback[0] != '\0')
            _exit(32);
        {
            static const unsigned char png_data[] = {
                0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a,
                0x00, 0xff, 0x7f, 0x42
            };
            static const unsigned char binary_data[] = {
                0x00, 0x01, 0x7f, 0x80, 0xfe, 0xff
            };
            static const char rich_text[] = "multiple MIME formats";
            const LhClipboardData rich_formats[] = {
                {"text/plain;charset=utf-8", rich_text,
                 sizeof(rich_text) - 1},
                {"image/png", png_data, sizeof(png_data)},
                {"application/octet-stream", binary_data,
                 sizeof(binary_data)}
            };
            const LhClipboardData duplicate_formats[] = {
                {"image/png", png_data, sizeof(png_data)},
                {"IMAGE/PNG", png_data, sizeof(png_data)}
            };
            const LhClipboardData invalid_mime[] = {
                {"text/plain\\r\\nX-Evil: yes", rich_text,
                 sizeof(rich_text) - 1}
            };
            const LhClipboardData oversized_format[] = {
                {"application/octet-stream", binary_data,
                 (size_t)LH_PROTOCOL_CLIPBOARD_MAX_BYTES + 1u}
            };
            LhClipboardOffer offer;
            unsigned char returned[32];
            size_t returned_length = 0;
            uint32_t generation = 0;

            memset(&offer, 0, sizeof(offer));
            offer.fd = -1;
            errno = 0;
            if (lh_client_clipboard_offer_set(
                    &client, duplicate_formats, 2) == 0 || errno != EEXIST)
                _exit(52);
            errno = 0;
            if (lh_client_clipboard_offer_set(
                    &client, invalid_mime, 1) == 0 || errno != EINVAL)
                _exit(53);
            errno = 0;
            if (lh_client_clipboard_offer_set(
                    &client, oversized_format, 1) == 0 || errno != E2BIG)
                _exit(54);
            if (lh_client_clipboard_offer_set(
                    &client, rich_formats,
                    sizeof(rich_formats) / sizeof(rich_formats[0])) != 0) {
                fprintf(stderr, "CLIPBOARD_MIME_RED=set errno=%d (%s)\\n",
                        errno, strerror(errno));
                _exit(45);
            }
            if (protocol_test_wait_clipboard_event(
                    &peer, 3, &generation) != 0 ||
                lh_client_clipboard_offer_get(&peer, &offer) != 0 ||
                offer.format_count != 3 ||
                offer.data_size != sizeof(rich_text) - 1 +
                                   sizeof(png_data) + sizeof(binary_data))
                _exit(46);
            if (lh_client_clipboard_offer_read(
                    &offer, "image/png", returned, sizeof(returned),
                    &returned_length) != 0 ||
                returned_length != sizeof(png_data) ||
                memcmp(returned, png_data, sizeof(png_data)) != 0)
                _exit(47);
            errno = 0;
            returned_length = 0;
            if (lh_client_clipboard_offer_read(
                    &offer, "image/png", returned, 2,
                    &returned_length) == 0 ||
                errno != ENOSPC || returned_length != sizeof(png_data))
                _exit(51);
            if (lh_client_clipboard_offer_read(
                    &offer, "application/octet-stream", returned,
                    sizeof(returned), &returned_length) != 0 ||
                returned_length != sizeof(binary_data) ||
                memcmp(returned, binary_data, sizeof(binary_data)) != 0)
                _exit(48);
            if (lh_client_clipboard_offer_read(
                    &offer, "text/plain;charset=utf-8", returned,
                    sizeof(returned), &returned_length) != 0 ||
                returned_length != sizeof(rich_text) - 1 ||
                memcmp(returned, rich_text, returned_length) != 0)
                _exit(49);
            errno = 0;
            if (lh_client_clipboard_offer_read(
                    &offer, "text/html", returned, sizeof(returned),
                    &returned_length) == 0 || errno != ENOENT)
                _exit(50);
            lh_client_clipboard_offer_close(&offer);
        }
        lh_client_close(&peer);
    }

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
    if (lh_client_poll_event(&client, &event, 1000) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_RESIZE ||
        event.x != 2 || event.y != 3 ||
        event.width != 96 || event.height != 72)
        _exit(33);
    {
        int old_memfd = client.memfd;
        uint32_t *old_pixels = client.pixels;

        errno = 0;
        if (lh_client_window_resize(&client, event.x, event.y,
                                    event.width - 1, event.height) != -1 ||
            errno != EINVAL || client.memfd != old_memfd ||
            client.pixels != old_pixels ||
            client.width != 80 || client.height != 60)
            _exit(34);
    }
    if (lh_client_window_resize(&client, event.x, event.y,
                                event.width, event.height) != 0 ||
        client.width != 96 || client.height != 72 ||
        client.pixels[0] != UINT32_C(0x00123456) ||
        client.pixels[59 * 96 + 79] != UINT32_C(0x00123456) ||
        client.pixels[60 * 96 + 80] != 0)
        _exit(35);
    seals = fcntl(client.memfd, F_GET_SEALS);
    if (seals < 0 ||
        (seals & (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL)) !=
            (F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) ||
        ftruncate(client.memfd, 0) == 0)
        _exit(36);
    client.pixels[71 * client.width + 95] = UINT32_C(0x000abcde);
    if (lh_client_present(&client,
                          (LhRect){0, 0, client.width, client.height}) != 0)
        _exit(37);
    if (lh_client_move(&client, 4, 5) != 0)
        _exit(17);
    if (lh_client_poll_event(&client, &event, 1500) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_RESIZE ||
        event.x != 8 || event.y != 4 ||
        event.width != 144 || event.height != 112)
        _exit(41);
    if (lh_client_window_resize(&client, event.x, event.y,
                                event.width, event.height) != 0 ||
        client.width != 144 || client.height != 112)
        _exit(42);
    if (lh_client_poll_event(&client, &event, 1500) != 1 ||
        event.kind != LH_PROTOCOL_EVENT_RESIZE ||
        event.x != 4 || event.y != 5 ||
        event.width != 96 || event.height != 72)
        _exit(43);
    if (lh_client_window_resize(&client, event.x, event.y,
                                event.width, event.height) != 0 ||
        client.width != 96 || client.height != 72)
        _exit(44);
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
    int saw_resize = 0;
    int saw_move = 0;
    int sent_input = 0;
    int sent_text = 0;
    int sent_resize = 0;
    int sent_maximize = 0;
    int saw_maximize = 0;
    int sent_restore = 0;
    int saw_restore = 0;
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
    if (lh_compositor_init(&compositor, 160, 120,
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

    for (attempt = 0; attempt < 5000; ++attempt) {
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
                if (x == 2 && y == 3 && width == 80 && height == 60)
                    saw_create = 1;
                if (x == 2 && y == 3 && width == 96 && height == 72 &&
                    surface &&
                    surface->pixels[0] == UINT32_C(0x00123456) &&
                    surface->pixels[59 * surface->stride + 79] ==
                        UINT32_C(0x00123456) &&
                    surface->pixels[60 * surface->stride + 80] == 0 &&
                    surface->pixels[71 * surface->stride + 95] ==
                        UINT32_C(0x000abcde))
                    saw_resize = 1;
                if (x == 4 && y == 5 &&
                    width == 96 && height == 72) {
                    saw_move = 1;
                    if (!sent_maximize) {
                        if (lh_protocol_server_request_toggle_maximize(
                                &server, &compositor, id,
                                8, 4, 144, 112) != 0)
                            goto done;
                        sent_maximize = 1;
                    }
                }
                {
                    int maximized = lh_compositor_window_is_maximized(
                        &compositor, id);
                    if (maximized < 0)
                        goto done;
                    if (maximized) {
                        saw_maximize = 1;
                        if (x != 8 || y != 4 ||
                            width != 144 || height != 112)
                            goto done;
                        if (!sent_restore) {
                            if (lh_protocol_server_request_toggle_maximize(
                                    &server, &compositor, id,
                                    8, 4, 144, 112) != 0)
                                goto done;
                            sent_restore = 1;
                        }
                    } else if (saw_maximize && sent_restore &&
                               x == 4 && y == 5 &&
                               width == 96 && height == 72) {
                        saw_restore = 1;
                        if (!sent_close) {
                            if (lh_protocol_server_request_close(
                                    &server, &compositor, id) != 0)
                                goto done;
                            sent_close = 1;
                        }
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
                    if (lh_protocol_server_request_resize(
                            &server, &compositor, id, 2, 3, 96, 72) != 0)
                        goto done;
                    sent_input = 1;
                    sent_text = 1;
                    sent_resize = 1;
                }
            }
        }
        if (waitpid(child, &status, WNOHANG) == child) {
            child_done = 1;
            if (!WIFEXITED(status))
                fprintf(stderr, "LOCAL_PROTOCOL_CHILD_SIGNAL=%d\n",
                        WIFSIGNALED(status) ? WTERMSIG(status) : 0);
            else if (WEXITSTATUS(status) != 0)
                fprintf(stderr, "LOCAL_PROTOCOL_CHILD_EXIT=%d\n",
                        WEXITSTATUS(status));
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
        !saw_create || !saw_present || !saw_resize || !saw_move ||
        !sent_input || !sent_text || !sent_resize ||
        !sent_maximize || !saw_maximize ||
        !sent_restore || !saw_restore || !sent_close ||
        !saw_title || !saw_opacity ||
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
