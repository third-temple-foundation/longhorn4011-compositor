#include "lh_protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int clipboard_utf8_valid(const unsigned char *text, size_t length)
{
    size_t i = 0;

    while (i < length) {
        uint32_t codepoint;
        uint32_t minimum;
        unsigned char first = text[i++];
        size_t continuation, j;

        if (first == 0)
            return 0;
        if (first < 0x80)
            continue;
        if (first >= 0xc2 && first <= 0xdf) {
            codepoint = first & 0x1f;
            minimum = 0x80;
            continuation = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            codepoint = first & 0x0f;
            minimum = 0x800;
            continuation = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            codepoint = first & 0x07;
            minimum = 0x10000;
            continuation = 3;
        } else {
            return 0;
        }
        if (continuation > length - i)
            return 0;
        for (j = 0; j < continuation; ++j) {
            unsigned char next = text[i++];
            if ((next & 0xc0) != 0x80)
                return 0;
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        if (codepoint < minimum || codepoint > 0x10ffff ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff))
            return 0;
    }
    return 1;
}

static void client_release(LhProtocolClient *client,
                           LhCompositor *compositor, int close_socket);
static int client_queue_packet(LhProtocolClient *client,
                               const LhProtocolMessage *message);

static void clipboard_notify_clients(LhProtocolServer *server,
                                     LhProtocolClient *source)
{
    LhProtocolMessage message;
    size_t i;

    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.event_kind = LH_PROTOCOL_EVENT_CLIPBOARD;
    message.event_code = server->clipboard_generation;
    message.event_value = (int32_t)server->clipboard_format_count;

    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        LhProtocolClient *target = &server->clients[i];

        if (target == source || target->fd < 0)
            continue;
        message.window_id = target->window_id;
        (void)client_queue_packet(target, &message);
    }
}

static void client_init(LhProtocolClient *client)
{
    size_t i;
    memset(client, 0, sizeof(*client));
    client->fd = -1;
    client->memfd = -1;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE; ++i)
        client->output_fd[i] = -1;
}

void lh_protocol_server_init(LhProtocolServer *server)
{
    size_t i;

    if (!server)
        return;
    memset(server, 0, sizeof(*server));
    server->fd = -1;
    server->clipboard_fd = -1;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i)
        client_init(&server->clients[i]);
}


static int clipboard_mime_token_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '!' || c == '#' ||
           c == '    if (!client)
        return;
    if (client->window_id && compositor)
        (void)lh_compositor_window_destroy(compositor, client->window_id);
    if (client->pixels && client->map_size)
        (void)munmap((void *)client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    if (close_socket && client->fd >= 0)
        close(client->fd);
    client_init(client);
}

static int client_queue_packet_fd(LhProtocolClient *client,
                                   const LhProtocolMessage *message,
                                   int send_fd)
{
    size_t index;
    int queued_fd = -1;

    if (!client || !message || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
    if (client->output_count == LH_PROTOCOL_OUTPUT_QUEUE) {
        if (send_fd < 0 && message->type == LH_PROTOCOL_EVENT &&
            (message->event_kind == LH_INPUT_POINTER_REL ||
             message->event_kind == LH_INPUT_POINTER_ABS)) {
            size_t distance;
            for (distance = 0; distance < client->output_count; ++distance) {
                size_t pending_index =
                    (client->output_head + client->output_count - 1 -
                     distance) % LH_PROTOCOL_OUTPUT_QUEUE;
                LhProtocolMessage *pending = &client->output[pending_index];
                if (pending->type != LH_PROTOCOL_EVENT ||
                    (pending->event_kind != LH_INPUT_POINTER_REL &&
                     pending->event_kind != LH_INPUT_POINTER_ABS))
                    break;
                if (pending->event_kind != message->event_kind ||
                    pending->event_code != message->event_code ||
                    pending->window_id != message->window_id)
                    continue;
                if (message->event_kind == LH_INPUT_POINTER_REL) {
                    int64_t value =
                        (int64_t)pending->event_value + message->event_value;
                    if (value > INT32_MAX) value = INT32_MAX;
                    if (value < INT32_MIN) value = INT32_MIN;
                    pending->event_value = (int32_t)value;
                } else {
                    pending->event_value = message->event_value;
                }
                pending->event_time_us = message->event_time_us;
                pending->pointer_x = message->pointer_x;
                pending->pointer_y = message->pointer_y;
                return 0;
            }
        }
        client->disconnect_pending = 1;
        errno = ENOBUFS;
        return -1;
    }
    if (send_fd >= 0) {
        queued_fd = fcntl(send_fd, F_DUPFD_CLOEXEC, 0);
        if (queued_fd < 0)
            return -1;
    }
    index = (client->output_head + client->output_count) %
            LH_PROTOCOL_OUTPUT_QUEUE;
    client->output[index] = *message;
    client->output_fd[index] = queued_fd;
    ++client->output_count;
    return 0;
}

static int client_queue_packet(LhProtocolClient *client,
                               const LhProtocolMessage *message)
{
    return client_queue_packet_fd(client, message, -1);
}

static int client_flush_output(LhProtocolClient *client)
{
    if (!client || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
    while (client->output_count) {
        size_t index = client->output_head;
        const LhProtocolMessage *message = &client->output[index];
        struct iovec vector;
        struct msghdr header;
        union {
            struct cmsghdr alignment;
            unsigned char bytes[CMSG_SPACE(sizeof(int))];
        } control;
        ssize_t sent;

        memset(&header, 0, sizeof(header));
        memset(&control, 0, sizeof(control));
        vector.iov_base = (void *)message;
        vector.iov_len = sizeof(*message);
        header.msg_iov = &vector;
        header.msg_iovlen = 1;
        if (client->output_fd[index] >= 0) {
            struct cmsghdr *cmsg;
            header.msg_control = control.bytes;
            header.msg_controllen = sizeof(control.bytes);
            cmsg = CMSG_FIRSTHDR(&header);
            cmsg->cmsg_level = SOL_SOCKET;
            cmsg->cmsg_type = SCM_RIGHTS;
            cmsg->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(cmsg), &client->output_fd[index],
                   sizeof(client->output_fd[index]));
        }
        do {
            sent = sendmsg(client->fd, &header,
                           MSG_DONTWAIT | MSG_NOSIGNAL);
        } while (sent < 0 && errno == EINTR);
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        if (sent != (ssize_t)sizeof(*message)) {
            errno = EIO;
            return -1;
        }
        if (client->output_fd[index] >= 0) {
            close(client->output_fd[index]);
            client->output_fd[index] = -1;
        }
        client->output_head = (client->output_head + 1) %
                              LH_PROTOCOL_OUTPUT_QUEUE;
        --client->output_count;
    }
    return 0;
}


int lh_protocol_queue_self_test(void)
{
    LhProtocolClient client;
    LhProtocolMessage message;
    int pair[2];
    size_t i;
    size_t last;

    memset(&client, 0, sizeof(client));
    client.fd = -1;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK |
                   SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    client.fd = pair[0];
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = 7;

    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 5;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = REL_Y;
    message.event_value = -2;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;

    message.event_code = REL_X;
    message.event_value = 7;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_code = REL_Y;
    message.event_value = 9;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    last = (client.output_head + client.output_count - 2) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_REL ||
        client.output[last].event_code != REL_X ||
        client.output[last].event_value != 12)
        goto fail;
    last = (client.output_head + client.output_count - 1) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_REL ||
        client.output[last].event_code != REL_Y ||
        client.output[last].event_value != 7)
        goto fail;

    message.event_kind = LH_INPUT_KEY;
    message.event_code = KEY_ENTER;
    errno = 0;
    if (client_queue_packet(&client, &message) == 0 ||
        errno != ENOBUFS || !client.disconnect_pending)
        goto fail;

    client.disconnect_pending = 0;
    client.output_head = 0;
    client.output_count = 0;
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = INT32_MAX;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE; ++i) {
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    if (client_queue_packet(&client, &message) != 0 ||
        client.output[client.output_head].event_value != INT32_MAX)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    client.disconnect_pending = 0;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 13;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_kind = LH_INPUT_KEY;
    message.event_code = KEY_ENTER;
    message.event_value = 1;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 3;
    errno = 0;
    if (client_queue_packet(&client, &message) == 0 ||
        errno != ENOBUFS || !client.disconnect_pending)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    client.disconnect_pending = 0;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_ABS;
    message.event_code = ABS_X;
    message.event_value = 100;
    message.event_time_us = 10;
    message.pointer_x = 100;
    message.pointer_y = 40;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = ABS_Y;
    message.event_value = 200;
    message.event_time_us = 11;
    message.pointer_x = 100;
    message.pointer_y = 200;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_code = ABS_X;
    message.event_value = 240;
    message.event_time_us = 20;
    message.pointer_x = 240;
    message.pointer_y = 200;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = ABS_Y;
    message.event_value = 360;
    message.event_time_us = 21;
    message.pointer_x = 240;
    message.pointer_y = 360;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    last = (client.output_head + client.output_count - 2) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_ABS ||
        client.output[last].event_code != ABS_X ||
        client.output[last].event_value != 240 ||
        client.output[last].event_time_us != 20 ||
        client.output[last].pointer_x != 240 ||
        client.output[last].pointer_y != 200)
        goto fail;
    last = (client.output_head + client.output_count - 1) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_ABS ||
        client.output[last].event_code != ABS_Y ||
        client.output[last].event_value != 360 ||
        client.output[last].event_time_us != 21 ||
        client.output[last].pointer_x != 240 ||
        client.output[last].pointer_y != 360)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_MOVE;
    message.window_id = 7;
    message.x = 14;
    if (client_queue_packet(&client, &message) != 0 ||
        client_flush_output(&client) != 0 ||
        client.output_count != 0)
        goto fail;
    {
        LhProtocolMessage received;
        ssize_t count = recv(pair[1], &received, sizeof(received), 0);
        if (count != (ssize_t)sizeof(received) ||
            received.type != LH_PROTOCOL_MOVE ||
            received.window_id != 7 || received.x != 14)
            goto fail;
    }

    close(pair[0]);
    close(pair[1]);
    return 0;

fail:
    close(pair[0]);
    close(pair[1]);
    return 1;
}
static int send_reply_fd(LhProtocolClient *client,
                         const LhProtocolMessage *request,
                         int status, uint32_t window_id, int send_fd)
{
    LhProtocolMessage reply = *request;
    reply.status = status;
    reply.window_id = window_id;
    return client_queue_packet_fd(client, &reply, send_fd);
}

static int send_reply(LhProtocolClient *client,
                      const LhProtocolMessage *request,
                      int status, uint32_t window_id)
{
    return send_reply_fd(client, request, status, window_id, -1);
}

static int remove_stale_socket(const char *path)
{
    struct sockaddr_un address;
    struct stat before, after;
    int probe;
    int saved;

    if (lstat(path, &before) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISSOCK(before.st_mode) || before.st_uid != geteuid()) {
        errno = EEXIST;
        return -1;
    }

    probe = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (probe < 0)
        return -1;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (snprintf(address.sun_path, sizeof(address.sun_path), "%s",
                 path) >= (int)sizeof(address.sun_path)) {
        close(probe);
        errno = ENAMETOOLONG;
        return -1;
    }
    if (connect(probe, (struct sockaddr *)&address, sizeof(address)) == 0) {
        close(probe);
        errno = EADDRINUSE;
        return -1;
    }
    saved = errno;
    close(probe);
    if (saved != ECONNREFUSED && saved != ENOENT) {
        errno = saved;
        return -1;
    }

    if (lstat(path, &after) != 0)
        return errno == ENOENT ? 0 : -1;
    if (before.st_dev != after.st_dev || before.st_ino != after.st_ino ||
        !S_ISSOCK(after.st_mode) || after.st_uid != geteuid()) {
        errno = EAGAIN;
        return -1;
    }
    if (unlink(path) != 0 && errno != ENOENT)
        return -1;
    return 0;
}

int lh_protocol_server_open(LhProtocolServer *server)
{
    const char *runtime_dir;
    struct stat st;
    struct sockaddr_un address;
    int fd;
    int length;

    if (!server) {
        errno = EINVAL;
        return -1;
    }
    if (server->fd >= 0) {
        errno = EALREADY;
        return -1;
    }
    runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (!runtime_dir || !*runtime_dir) {
        errno = ENOENT;
        return -1;
    }
    if (lstat(runtime_dir, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077) != 0) {
        errno = EACCES;
        return -1;
    }

    length = snprintf(server->path, sizeof(server->path),
                      "%s/longhorn4011.sock", runtime_dir);
    if (length < 0 || (size_t)length >= sizeof(server->path)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    if (remove_stale_socket(server->path) != 0)
        return -1;

    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (snprintf(address.sun_path, sizeof(address.sun_path), "%s",
                 server->path) >= (int)sizeof(address.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    server->owns_path = 1;
    if (chmod(server->path, 0600) != 0 ||
        listen(fd, LH_PROTOCOL_MAX_CLIENTS) != 0) {
        int saved = errno;
        close(fd);
        unlink(server->path);
        server->owns_path = 0;
        errno = saved;
        return -1;
    }
    server->fd = fd;
    return 0;
}

static int accept_clients(LhProtocolServer *server)
{
    for (;;) {
        struct ucred credentials;
        socklen_t credentials_size = sizeof(credentials);
        LhProtocolClient *slot = NULL;
        int fd = accept4(server->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        size_t i;

        if (fd < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED,
                       &credentials, &credentials_size) != 0 ||
            credentials.uid != geteuid()) {
            close(fd);
            continue;
        }
        for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
            if (server->clients[i].fd < 0) {
                slot = &server->clients[i];
                break;
            }
        }
        if (!slot) {
            close(fd);
            continue;
        }
        client_init(slot);
        slot->fd = fd;
        slot->uid = credentials.uid;
    }
}

static int receive_message(int fd, LhProtocolMessage *message,
                           int *received_fd)
{
    struct iovec vector;
    struct msghdr header;
    union {
        struct cmsghdr alignment;
        unsigned char bytes[CMSG_SPACE(sizeof(int) * 4)];
    } control;
    struct cmsghdr *cmsg;
    ssize_t received;
    unsigned int fd_count = 0;

    memset(&header, 0, sizeof(header));
    memset(&control, 0, sizeof(control));
    *received_fd = -1;
    vector.iov_base = message;
    vector.iov_len = sizeof(*message);
    header.msg_iov = &vector;
    header.msg_iovlen = 1;
    header.msg_control = control.bytes;
    header.msg_controllen = sizeof(control.bytes);
    received = recvmsg(fd, &header, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    if (received <= 0)
        return (int)received;

    for (cmsg = CMSG_FIRSTHDR(&header); cmsg;
         cmsg = CMSG_NXTHDR(&header, cmsg)) {
        size_t count, i;
        int *fds;

        if (cmsg->cmsg_level != SOL_SOCKET ||
            cmsg->cmsg_type != SCM_RIGHTS ||
            cmsg->cmsg_len < CMSG_LEN(sizeof(int)))
            continue;
        count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        fds = (int *)CMSG_DATA(cmsg);
        for (i = 0; i < count; ++i) {
            if (fd_count++ == 0)
                *received_fd = fds[i];
            else
                close(fds[i]);
        }
    }

    if (received != (ssize_t)sizeof(*message) ||
        (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || fd_count > 1) {
        if (*received_fd >= 0)
            close(*received_fd);
        *received_fd = -1;
        errno = EMSGSIZE;
        return -2;
    }
    return (int)received;
}

static int validate_message(const LhProtocolMessage *message)
{
    return message->magic == LH_PROTOCOL_MAGIC &&
           message->version == LH_PROTOCOL_VERSION &&
           message->status == 0;
}

static int handle_create(LhProtocolClient *client, LhCompositor *compositor,
                         const LhProtocolMessage *message, int memfd)
{
    struct stat st;
    uint64_t bytes;
    void *mapping;
    LhSurface *surface;
    uint32_t id;
    uint32_t y;

    if (client->window_id || memfd < 0 ||
        !memchr(message->title, '\0', sizeof(message->title)) ||
        !message->width || !message->height ||
        message->width > compositor->output.width ||
        message->height > compositor->output.height) {
        errno = EINVAL;
        return -1;
    }
    bytes = (uint64_t)message->width * message->height * sizeof(uint32_t);
    if (bytes > LH_PROTOCOL_MAX_SURFACE_BYTES || bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    if (fcntl(memfd, F_GET_SEALS) < 0 ||
        fcntl(memfd, F_ADD_SEALS,
              F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0)
        return -1;
    if (fstat(memfd, &st) != 0)
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size < bytes) {
        errno = EINVAL;
        return -1;
    }
    mapping = mmap(NULL, (size_t)bytes, PROT_READ, MAP_SHARED, memfd, 0);
    if (mapping == MAP_FAILED)
        return -1;
    if (lh_compositor_window_create(compositor, message->x, message->y,
                                    message->width, message->height,
                                    &id) != 0) {
        int saved = compositor->window_count >= LH_COMPOSITOR_MAX_WINDOWS
            ? ENOSPC : ENOMEM;
        munmap(mapping, (size_t)bytes);
        errno = saved;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, id);
    if (!surface) {
        (void)lh_compositor_window_destroy(compositor, id);
        munmap(mapping, (size_t)bytes);
        errno = EFAULT;
        return -1;
    }
    for (y = 0; y < message->height; ++y) {
        memcpy(surface->pixels + (size_t)y * surface->stride,
               (const uint32_t *)mapping + (size_t)y * message->width,
               (size_t)message->width * sizeof(uint32_t));
    }
    if (lh_compositor_window_damage(compositor, id,
                                    (LhRect){0, 0, message->width,
                                             message->height}) != 0) {
        (void)lh_compositor_window_destroy(compositor, id);
        munmap(mapping, (size_t)bytes);
        errno = EINVAL;
        return -1;
    }

    if (lh_compositor_window_set_title(compositor, id,
            message->title[0] ? message->title : "Application") != 0) {
        int saved = errno;
        (void)lh_compositor_window_destroy(compositor, id);
        (void)munmap(mapping, (size_t)bytes);
        errno = saved;
        return -1;
    }
    (void)lh_compositor_focus(compositor, id);
    client->memfd = memfd;
    client->pixels = mapping;
    client->map_size = (size_t)bytes;
    client->width = message->width;
    client->height = message->height;
    client->window_id = id;
    return 0;
}

static int handle_resize(LhProtocolClient *client,
                         LhCompositor *compositor,
                         const LhProtocolMessage *message, int memfd)
{
    struct stat st;
    uint64_t bytes;
    void *mapping;
    LhSurface *surface;
    uint32_t row;
    int32_t old_x, old_y, restore_x, restore_y;
    uint32_t old_width, old_height, restore_width, restore_height;
    uint32_t resize_action;

    if (!client->window_id || message->window_id != client->window_id ||
        memfd < 0 || !client->resize_pending ||
        message->x != client->pending_x ||
        message->y != client->pending_y ||
        message->width != client->pending_width ||
        message->height != client->pending_height) {
        errno = EINVAL;
        return -1;
    }
    if (message->width < LH_PROTOCOL_MIN_WIDTH ||
        message->height < LH_PROTOCOL_MIN_HEIGHT ||
        message->width > compositor->output.width ||
        message->height > compositor->output.height) {
        errno = ERANGE;
        return -1;
    }
    if ((uint64_t)message->width >
        LH_PROTOCOL_MAX_SURFACE_BYTES / sizeof(uint32_t) /
            message->height) {
        errno = EFBIG;
        return -1;
    }
    bytes = (uint64_t)message->width * message->height * sizeof(uint32_t);
    if (bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    resize_action = client->pending_resize_action;
    if (lh_compositor_window_get_geometry(
            compositor, client->window_id, &old_x, &old_y,
            &old_width, &old_height) != 0 ||
        old_width != client->width || old_height != client->height) {
        errno = EFAULT;
        return -1;
    }
    if (fcntl(memfd, F_GET_SEALS) < 0 ||
        fcntl(memfd, F_ADD_SEALS,
              F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0)
        return -1;
    if (fstat(memfd, &st) != 0)
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size != bytes) {
        errno = EINVAL;
        return -1;
    }
    mapping = mmap(NULL, (size_t)bytes, PROT_READ, MAP_SHARED, memfd, 0);
    if (mapping == MAP_FAILED)
        return -1;

    if (resize_action == LH_PROTOCOL_RESIZE_MAXIMIZE) {
        if (lh_compositor_window_maximize(
                compositor, client->window_id, message->x, message->y,
                message->width, message->height) != 0) {
            int saved = errno;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else if (resize_action == LH_PROTOCOL_RESIZE_RESTORE) {
        if (lh_compositor_window_get_restore_geometry(
                compositor, client->window_id, &restore_x, &restore_y,
                &restore_width, &restore_height) != 0 ||
            restore_x != message->x || restore_y != message->y ||
            restore_width != message->width ||
            restore_height != message->height ||
            lh_compositor_window_restore(
                compositor, client->window_id) != 0) {
            int saved = errno ? errno : EINVAL;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else if (resize_action == LH_PROTOCOL_RESIZE_NORMAL) {
        if (lh_compositor_window_resize(compositor, client->window_id,
                                        message->x, message->y,
                                        message->width, message->height) != 0) {
            int saved = errno;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else {
        munmap(mapping, (size_t)bytes);
        errno = EPROTO;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, client->window_id);
    if (!surface || surface->width != message->width ||
        surface->height != message->height) {
        if (resize_action == LH_PROTOCOL_RESIZE_MAXIMIZE)
            (void)lh_compositor_window_restore(compositor, client->window_id);
        else if (resize_action == LH_PROTOCOL_RESIZE_RESTORE)
            (void)lh_compositor_window_maximize(
                compositor, client->window_id, old_x, old_y,
                old_width, old_height);
        else
            (void)lh_compositor_window_resize(
                compositor, client->window_id, old_x, old_y,
                old_width, old_height);
        munmap(mapping, (size_t)bytes);
        errno = EFAULT;
        return -1;
    }
    for (row = 0; row < message->height; ++row) {
        memcpy(surface->pixels + (size_t)row * surface->stride,
               (const uint32_t *)mapping + (size_t)row * message->width,
               (size_t)message->width * sizeof(uint32_t));
    }
    /*
     * The compositor resize operation already damaged the complete old and
     * new window bounds. The pixels copied above are visible on that damage.
     */

    {
        const uint32_t *old_pixels = client->pixels;
        size_t old_size = client->map_size;
        int old_memfd = client->memfd;

        client->pixels = mapping;
        client->map_size = (size_t)bytes;
        client->memfd = memfd;
        client->width = message->width;
        client->height = message->height;
        client->resize_pending = 0;
        client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
        client->pending_x = 0;
        client->pending_y = 0;
        client->pending_width = 0;
        client->pending_height = 0;
        if (old_pixels && old_size)
            (void)munmap((void *)old_pixels, old_size);
        if (old_memfd >= 0)
            close(old_memfd);
    }
    return 0;
}

static int handle_present(LhProtocolClient *client, LhCompositor *compositor,
                          const LhProtocolMessage *message)
{
    LhSurface *surface;
    int64_t right = (int64_t)message->damage.x + message->damage.width;
    int64_t bottom = (int64_t)message->damage.y + message->damage.height;
    uint32_t y;

    if (!client->window_id || message->window_id != client->window_id ||
        message->damage.x < 0 || message->damage.y < 0 ||
        right > client->width || bottom > client->height) {
        errno = EINVAL;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, client->window_id);
    if (!surface) {
        errno = EFAULT;
        return -1;
    }
    for (y = (uint32_t)message->damage.y;
         y < (uint32_t)bottom; ++y) {
        memcpy(surface->pixels + (size_t)y * surface->stride +
                   (uint32_t)message->damage.x,
               client->pixels + (size_t)y * client->width +
                   (uint32_t)message->damage.x,
               (size_t)message->damage.width * sizeof(uint32_t));
    }
    return lh_compositor_window_damage(compositor, client->window_id,
                                       message->damage);
}

static int handle_client_message(LhProtocolServer *server,
                                 LhProtocolClient *client,
                                 LhCompositor *compositor)
{
    LhProtocolMessage message;
    int received_fd = -1;
    int rc = receive_message(client->fd, &message, &received_fd);
    int status = 0;
    int reply_fd = -1;

    if (rc == 0)
        return 1;
    if (rc == -1) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return 0;
        return 1;
    }
    if (rc < 0 || !validate_message(&message)) {
        if (received_fd >= 0)
            close(received_fd);
        return 1;
    }

    if (message.type == LH_PROTOCOL_CREATE) {
        if (received_fd < 0) {
            status = -EINVAL;
        } else if (message.window_id != 0) {
            close(received_fd);
            received_fd = -1;
            status = -EINVAL;
        } else if (handle_create(client, compositor, &message,
                                 received_fd) != 0) {
            status = -errno;
            close(received_fd);
            received_fd = -1;
        } else {
            received_fd = -1;
        }
    } else if (message.type == LH_PROTOCOL_RESIZE) {
        if (received_fd < 0) {
            status = -EINVAL;
        } else if (handle_resize(client, compositor, &message,
                                 received_fd) != 0) {
            status = -errno;
            close(received_fd);
            received_fd = -1;
        } else {
            received_fd = -1;
        }
    } else if (message.type == LH_PROTOCOL_CLIPBOARD_SET) {
        if (received_fd < 0 || !client->window_id ||
            message.window_id != client->window_id) {
            status = -EINVAL;
            if (received_fd >= 0) {
                close(received_fd);
                received_fd = -1;
            }
        } else if (clipboard_offer_validate(received_fd, &message) != 0) {
            status = -errno;
            close(received_fd);
            received_fd = -1;
        } else {
            if (server->clipboard_fd >= 0)
                close(server->clipboard_fd);
            server->clipboard_fd = received_fd;
            received_fd = -1;
            server->clipboard_data_size = message.clipboard_data_size;
            server->clipboard_format_count = message.clipboard_format_count;
            memcpy(server->clipboard_formats, message.clipboard_formats,
                   sizeof(server->clipboard_formats));
            ++server->clipboard_generation;
            if (!server->clipboard_generation)
                ++server->clipboard_generation;
            clipboard_notify_clients(server, client);
        }
    } else {
        if (received_fd >= 0) {
            close(received_fd);
            received_fd = -1;
            status = -EINVAL;
        } else if (message.type == LH_PROTOCOL_PRESENT) {
            if (handle_present(client, compositor, &message) != 0)
                status = -errno;
        } else if (message.type == LH_PROTOCOL_MOVE) {
            if (!client->window_id ||
                message.window_id != client->window_id ||
                lh_compositor_window_move(compositor, client->window_id,
                                          message.x, message.y) != 0)
                status = -EINVAL;
        } else if (message.type == LH_PROTOCOL_TITLE) {
            if (!client->window_id ||
                message.window_id != client->window_id ||
                !memchr(message.title, '\0', sizeof(message.title))) {
                status = -EINVAL;
            } else if (lh_compositor_window_set_title(
                           compositor, client->window_id,
                           message.title) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_OPACITY) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (message.opacity > UINT8_MAX) {
                status = -ERANGE;
            } else if (lh_compositor_window_set_opacity(
                           compositor, client->window_id,
                           message.opacity) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_PIXEL_FORMAT) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (lh_compositor_window_set_pixel_format(
                           compositor, client->window_id,
                           message.pixel_format) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_CLIPBOARD_GET) {
            if (message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (server->clipboard_fd < 0) {
                status = -ENODATA;
            } else {
                message.clipboard_format_count =
                    server->clipboard_format_count;
                message.clipboard_data_size =
                    server->clipboard_data_size;
                memcpy(message.clipboard_formats,
                       server->clipboard_formats,
                       sizeof(server->clipboard_formats));
                reply_fd = server->clipboard_fd;
            }

        } else if (message.type == LH_PROTOCOL_DESTROY) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else {
                if (client->window_id)
                    (void)lh_compositor_window_destroy(compositor,
                                                       client->window_id);
                client->window_id = 0;
                if (client->pixels && client->map_size)
                    (void)munmap((void *)client->pixels, client->map_size);
                if (client->memfd >= 0)
                    close(client->memfd);
                client->pixels = NULL;
                client->memfd = -1;
                client->map_size = 0;
                client->width = 0;
                client->height = 0;
                client->resize_pending = 0;
                client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
                client->pending_x = 0;
                client->pending_y = 0;
                client->pending_width = 0;
                client->pending_height = 0;
            }
        } else {
            status = -EINVAL;
        }
    }

    if (received_fd >= 0) {
        close(received_fd);
        received_fd = -1;
    }
    if (status != 0) {
        message.clipboard_format_count = 0;
        message.clipboard_data_size = 0;
        memset(message.clipboard_formats, 0,
               sizeof(message.clipboard_formats));
        reply_fd = -1;
    }
    if (send_reply_fd(client, &message, status,
                      client->window_id, reply_fd) != 0)
        return 1;

    return 0;
}

static LhProtocolClient *client_for_window(LhProtocolServer *server,
                                                   uint32_t window_id)
{
    size_t i;

    if (!server || !window_id)
        return NULL;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        if (server->clients[i].fd >= 0 &&
            server->clients[i].window_id == window_id)
            return &server->clients[i];
    }
    return NULL;
}

static int send_window_event(LhProtocolServer *server,
                             LhCompositor *compositor,
                             uint32_t window_id, uint32_t kind,
                             uint32_t code, int32_t value, int64_t time_us,
                             int32_t pointer_x, int32_t pointer_y)
{
    LhProtocolClient *client = client_for_window(server, window_id);
    LhProtocolMessage message;

    (void)compositor;
    if (!client)
        return 0;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = window_id;
    message.event_kind = kind;
    message.event_code = code;
    message.event_value = value;
    message.event_time_us = time_us;
    message.pointer_x = pointer_x;
    message.pointer_y = pointer_y;
    return client_queue_packet(client, &message);
}

int lh_protocol_server_sync_focus(LhProtocolServer *server,
                                  LhCompositor *compositor)
{
    uint32_t old_id, new_id;

    if (!server || !compositor)
        return -1;
    old_id = server->focused_window_id;
    new_id = compositor->focused_id;
    if (old_id == new_id)
        return 0;
    server->focused_window_id = new_id;
    if (old_id)
        (void)send_window_event(server, compositor, old_id,
                                LH_PROTOCOL_EVENT_FOCUS, 0, 0, 0, 0, 0);
    if (new_id)
        (void)send_window_event(server, compositor, new_id,
                                LH_PROTOCOL_EVENT_FOCUS, 0, 1, 0, 0, 0);
    if (server->focused_window_id != compositor->focused_id)
        server->focused_window_id = compositor->focused_id;
    return 0;
}

int lh_protocol_server_send_input(LhProtocolServer *server,
                                  LhCompositor *compositor,
                                  const LhInputEvent *event,
                                  int32_t pointer_x, int32_t pointer_y)
{
    if (!server || !compositor || !event)
        return -1;
    (void)lh_protocol_server_sync_focus(server, compositor);
    if (!compositor->focused_id)
        return 0;
    return send_window_event(server, compositor, compositor->focused_id,
                             (uint32_t)event->kind, event->code,
                             event->value, event->time_us,
                             pointer_x, pointer_y);
}

int lh_protocol_server_send_input_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, const LhInputEvent *event,
    int32_t pointer_x, int32_t pointer_y)
{
    if (!server || !compositor || !window_id || !event) {
        errno = EINVAL;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             (uint32_t)event->kind, event->code,
                             event->value, event->time_us,
                             pointer_x, pointer_y);
}

int lh_protocol_server_send_text(LhProtocolServer *server,
                                 LhCompositor *compositor,
                                 uint32_t codepoint)
{
    if (!server || !compositor || codepoint < 0x20 ||
        codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        errno = EINVAL;
        return -1;
    }
    (void)lh_protocol_server_sync_focus(server, compositor);
    if (!compositor->focused_id)
        return 0;
    return send_window_event(server, compositor, compositor->focused_id,
                             LH_PROTOCOL_EVENT_TEXT, codepoint, 1, 0, 0, 0);
}

int lh_protocol_server_send_text_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, uint32_t codepoint)
{
    if (!server || !compositor || !window_id || codepoint < 0x20 ||
        codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        errno = EINVAL;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             LH_PROTOCOL_EVENT_TEXT, codepoint, 1, 0, 0, 0);
}

int lh_protocol_server_request_resize(LhProtocolServer *server,
                                      LhCompositor *compositor,
                                      uint32_t window_id, int32_t x,
                                      int32_t y, uint32_t width,
                                      uint32_t height)
{
    LhProtocolClient *client;
    LhProtocolMessage message;
    int64_t right = (int64_t)x + width;
    int64_t bottom = (int64_t)y + height;

    if (!server || !compositor || !window_id || x < 0 || y < 0 ||
        width < LH_PROTOCOL_MIN_WIDTH ||
        height < LH_PROTOCOL_MIN_HEIGHT ||
        width > compositor->output.width ||
        height > compositor->output.height ||
        right > compositor->output.width ||
        bottom > compositor->output.height) {
        errno = EINVAL;
        return -1;
    }
    client = client_for_window(server, window_id);
    if (!client) {
        errno = ENOENT;
        return -1;
    }
    if (client->resize_pending) {
        errno = EBUSY;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = window_id;
    message.event_kind = LH_PROTOCOL_EVENT_RESIZE;
    message.x = x;
    message.y = y;
    message.width = width;
    message.height = height;
    if (client_queue_packet(client, &message) != 0)
        return -1;

    client->resize_pending = 1;
    client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
    client->pending_x = x;
    client->pending_y = y;
    client->pending_width = width;
    client->pending_height = height;
    return 0;
}

int lh_protocol_server_request_toggle_maximize(
    LhProtocolServer *server, LhCompositor *compositor, uint32_t window_id,
    int32_t maximize_x, int32_t maximize_y,
    uint32_t maximize_width, uint32_t maximize_height)
{
    LhProtocolClient *client;
    int maximized;
    int32_t x, y;
    uint32_t width, height;
    uint32_t action;

    if (!server || !compositor || !window_id) {
        errno = EINVAL;
        return -1;
    }
    client = client_for_window(server, window_id);
    if (!client) {
        errno = ENOENT;
        return -1;
    }
    if (client->resize_pending) {
        errno = EBUSY;
        return -1;
    }
    maximized = lh_compositor_window_is_maximized(compositor, window_id);
    if (maximized < 0)
        return -1;
    if (maximized) {
        if (lh_compositor_window_get_restore_geometry(
                compositor, window_id, &x, &y, &width, &height) != 0)
            return -1;
        action = LH_PROTOCOL_RESIZE_RESTORE;
    } else {
        x = maximize_x;
        y = maximize_y;
        width = maximize_width;
        height = maximize_height;
        action = LH_PROTOCOL_RESIZE_MAXIMIZE;
    }
    if (lh_protocol_server_request_resize(server, compositor, window_id,
                                          x, y, width, height) != 0)
        return -1;
    client->pending_resize_action = action;
    return 0;
}

int lh_protocol_server_request_close(LhProtocolServer *server,
                                     LhCompositor *compositor,
                                     uint32_t window_id)
{
    if (!server || !compositor || !window_id) {
        errno = EINVAL;
        return -1;
    }
    if (!client_for_window(server, window_id)) {
        errno = ENOENT;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             LH_PROTOCOL_EVENT_CLOSE, 0, 1, 0, 0, 0);
}

int lh_protocol_server_dispatch(LhProtocolServer *server,
                                LhCompositor *compositor)
{
    struct pollfd fds[1 + LH_PROTOCOL_MAX_CLIENTS];
    size_t map[LH_PROTOCOL_MAX_CLIENTS];
    nfds_t count = 0;
    nfds_t i;
    int ready;

    if (!server || !compositor)
        return 0;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        LhProtocolClient *client = &server->clients[i];
        if (client->fd >= 0 && client->disconnect_pending)
            client_release(client, compositor, 1);
    }
    if (server->fd < 0)
        return 0;
    fds[count++] = (struct pollfd){.fd = server->fd, .events = POLLIN};
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        if (server->clients[i].fd >= 0) {
            fds[count] = (struct pollfd){
                .fd = server->clients[i].fd,
                .events = (short)(POLLIN |
                    (server->clients[i].output_count ? POLLOUT : 0))
            };
            map[count - 1] = i;
            ++count;
        }
    }
    do {
        ready = poll(fds, count, 0);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0)
        return -1;
    if (ready == 0) {
        (void)lh_protocol_server_sync_focus(server, compositor);
        return 0;
    }

    if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        errno = EIO;
        return -1;
    }
    if (fds[0].revents & POLLIN) {
        if (accept_clients(server) != 0)
            return -1;
    }
    for (i = 1; i < count; ++i) {
        LhProtocolClient *client = &server->clients[map[i - 1]];
        int close_client = 0;

        if (client->fd < 0)
            continue;
        if (fds[i].revents & POLLIN)
            close_client = handle_client_message(server, client, compositor);
        if (!close_client && client->fd >= 0 &&
            ((fds[i].revents & POLLOUT) || client->output_count) &&
            client_flush_output(client) != 0)
            close_client = 1;
        if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
            close_client = 1;
        if (close_client)
            client_release(client, compositor, 1);
    }
    (void)lh_protocol_server_sync_focus(server, compositor);
    return ready;
}

void lh_protocol_server_close(LhProtocolServer *server,
                              LhCompositor *compositor)
{
    size_t i;

    if (!server)
        return;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i)
        client_release(&server->clients[i], compositor, 1);
    if (server->clipboard_fd >= 0)
        close(server->clipboard_fd);
    if (server->fd >= 0)
        close(server->fd);
    if (server->owns_path && server->path[0])
        unlink(server->path);
    lh_protocol_server_init(server);
}

int lh_protocol_overflow_self_test(void)
{
    LhCompositor compositor;
    LhProtocolServer server;
    uint32_t window_id = 0;
    int client_pair[2] = {-1, -1};
    int result = 1;

    memset(&compositor, 0, sizeof(compositor));
    lh_protocol_server_init(&server);
    if (lh_compositor_init(&compositor, 32, 24, 0) != 0)
        goto done;
    if (lh_compositor_window_create(&compositor, 2, 3, 8, 6,
                                    &window_id) != 0)
        goto done;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC,
                   0, client_pair) != 0)
        goto done;
    server.clients[0].fd = client_pair[0];
    client_pair[0] = -1;
    server.clients[0].window_id = window_id;
    server.clients[0].disconnect_pending = 1;

    if (lh_protocol_server_dispatch(&server, &compositor) != 0 ||
        server.clients[0].fd >= 0 ||
        server.clients[0].window_id != 0 ||
        compositor.window_count != 0 ||
        compositor.focused_id != 0)
        goto done;
    result = 0;

done:
    lh_protocol_server_close(&server, &compositor);
    lh_compositor_destroy(&compositor);
    if (client_pair[0] >= 0)
        close(client_pair[0]);
    if (client_pair[1] >= 0)
        close(client_pair[1]);
    return result;
}
 || c == '%' || c == '&' || c == '*' ||
           c == '+' || c == '-' || c == '.' || c == '^' ||
           c == '_' || c == 39 || c == 96 || c == '|' || c == '~';
}

static int clipboard_mime_valid(const char *mime)
{
    const char *end;
    size_t size, slash = SIZE_MAX, semicolon = SIZE_MAX;
    size_t i, parameter_start;

    if (!mime) {
        errno = EINVAL;
        return -1;
    }
    end = memchr(mime, '\0', LH_PROTOCOL_MIME_SIZE);
    if (!end) {
        errno = EINVAL;
        return -1;
    }
    size = (size_t)(end - mime);
    for (i = 0; i < size; ++i) {
        unsigned char c = (unsigned char)mime[i];
        if (c < 0x21 || c > 0x7e) {
            errno = EINVAL;
            return -1;
        }
        if (c == '/' && semicolon == SIZE_MAX) {
            if (slash != SIZE_MAX) {
                errno = EINVAL;
                return -1;
            }
            slash = i;
        } else if (c == ';' && semicolon == SIZE_MAX) {
            semicolon = i;
        }
    }
    if (slash == SIZE_MAX || slash == 0 ||
        slash + 1 >= (semicolon == SIZE_MAX ? size : semicolon)) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < (semicolon == SIZE_MAX ? size : semicolon); ++i) {
        if (i != slash &&
            !clipboard_mime_token_char((unsigned char)mime[i])) {
            errno = EINVAL;
            return -1;
        }
    }
    if (semicolon != SIZE_MAX) {
        parameter_start = semicolon + 1;
        if (parameter_start == size) {
            errno = EINVAL;
            return -1;
        }
        for (i = parameter_start; i < size; ++i) {
            if (mime[i] == ';') {
                if (i == parameter_start || mime[i - 1] == '=') {
                    errno = EINVAL;
                    return -1;
                }
                parameter_start = i + 1;
            } else if (mime[i] == '=') {
                if (i == parameter_start || i + 1 == size) {
                    errno = EINVAL;
                    return -1;
                }
            } else if (!clipboard_mime_token_char((unsigned char)mime[i])) {
                errno = EINVAL;
                return -1;
            }
        }
    }
    return 0;
}

static int clipboard_mime_is_text_plain(const char *mime)
{
    return strncasecmp(mime, "text/plain", 10) == 0 &&
           (mime[10] == '\0' || mime[10] == ';');
}

static int clipboard_offer_validate(int fd,
                                    const LhProtocolMessage *message)
{
    struct stat st;
    uint64_t expected_offset = 0;
    uint32_t i, j;
    int seals;
    const int required = F_SEAL_SHRINK | F_SEAL_GROW |
                         F_SEAL_WRITE | F_SEAL_SEAL;
    void *mapping = MAP_FAILED;

    if (fd < 0 || !message ||
        message->clipboard_format_count == 0 ||
        message->clipboard_format_count > LH_PROTOCOL_CLIPBOARD_MAX_FORMATS ||
        message->clipboard_data_size > LH_PROTOCOL_CLIPBOARD_MAX_BYTES ||
        message->clipboard_data_size > (uint64_t)INT64_MAX) {
        errno = EINVAL;
        return -1;
    }
    seals = fcntl(fd, F_GET_SEALS);
    if (seals < 0)
        return -1;
    if ((seals & required) != required) {
        errno = EPERM;
        return -1;
    }
    if (fstat(fd, &st) != 0)
        return -1;
    if (st.st_size < 0 ||
        (uint64_t)st.st_size != message->clipboard_data_size) {
        errno = EINVAL;
        return -1;
    }

    for (i = 0; i < message->clipboard_format_count; ++i) {
        const LhProtocolClipboardFormat *format =
            &message->clipboard_formats[i];

        if (clipboard_mime_valid(format->mime) != 0)
            goto fail;
        for (j = 0; j < i; ++j) {
            if (strcasecmp(format->mime,
                           message->clipboard_formats[j].mime) == 0) {
                errno = EEXIST;
                goto fail;
            }
        }
        if (format->offset != expected_offset ||
            format->offset > message->clipboard_data_size ||
            format->length > message->clipboard_data_size - format->offset) {
            errno = EINVAL;
            goto fail;
        }
        expected_offset += format->length;
        if (clipboard_mime_is_text_plain(format->mime) && format->length) {
            if (mapping == MAP_FAILED) {
                mapping = mmap(NULL, (size_t)message->clipboard_data_size,
                               PROT_READ, MAP_SHARED, fd, 0);
                if (mapping == MAP_FAILED)
                    goto fail;
            }
            if (!clipboard_utf8_valid(
                    (const unsigned char *)mapping + (size_t)format->offset,
                    (size_t)format->length)) {
                errno = EILSEQ;
                goto fail;
            }
        }
    }
    if (expected_offset != message->clipboard_data_size) {
        errno = EINVAL;
        goto fail;
    }
    if (mapping != MAP_FAILED)
        (void)munmap(mapping, (size_t)message->clipboard_data_size);
    return 0;

fail:
    {
        int saved = errno;
        if (mapping != MAP_FAILED)
            (void)munmap(mapping, (size_t)message->clipboard_data_size);
        errno = saved;
    }
    return -1;
}

static void client_release(LhProtocolClient *client,
                           LhCompositor *compositor, int close_socket)
{
    if (!client)
        return;
    if (client->window_id && compositor)
        (void)lh_compositor_window_destroy(compositor, client->window_id);
    if (client->pixels && client->map_size)
        (void)munmap((void *)client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    {
        size_t i;
        for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE; ++i) {
            if (client->output_fd[i] >= 0)
                close(client->output_fd[i]);
        }
    }
    if (close_socket && client->fd >= 0)
        close(client->fd);
    client_init(client);
}

static int client_queue_packet(LhProtocolClient *client,
                                const LhProtocolMessage *message)
{
    size_t index;

    if (!client || !message || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
    if (client->output_count == LH_PROTOCOL_OUTPUT_QUEUE) {
        if (message->type == LH_PROTOCOL_EVENT &&
            (message->event_kind == LH_INPUT_POINTER_REL ||
             message->event_kind == LH_INPUT_POINTER_ABS)) {
            size_t distance;

            /*
             * Coalesce only inside the trailing uninterrupted motion run.
             * A key, button, focus, or other event is an ordering barrier.
             */
            for (distance = 0; distance < client->output_count; ++distance) {
                size_t pending_index =
                    (client->output_head + client->output_count - 1 -
                     distance) % LH_PROTOCOL_OUTPUT_QUEUE;
                LhProtocolMessage *pending =
                    &client->output[pending_index];

                if (pending->type != LH_PROTOCOL_EVENT ||
                    (pending->event_kind != LH_INPUT_POINTER_REL &&
                     pending->event_kind != LH_INPUT_POINTER_ABS))
                    break;
                if (pending->event_kind != message->event_kind ||
                    pending->event_code != message->event_code ||
                    pending->window_id != message->window_id)
                    continue;

                if (message->event_kind == LH_INPUT_POINTER_REL) {
                    int64_t accumulated =
                        (int64_t)pending->event_value + message->event_value;
                    if (accumulated > INT32_MAX)
                        accumulated = INT32_MAX;
                    if (accumulated < INT32_MIN)
                        accumulated = INT32_MIN;
                    pending->event_value = (int32_t)accumulated;
                } else {
                    /*
                     * Absolute coordinates are samples, not deltas.
                     * Keep the newest position when the queue is saturated.
                     */
                    pending->event_value = message->event_value;
                }
                pending->event_time_us = message->event_time_us;
                pending->pointer_x = message->pointer_x;
                pending->pointer_y = message->pointer_y;
                return 0;
            }
        }
        client->disconnect_pending = 1;
        errno = ENOBUFS;
        return -1;
    }
    index = (client->output_head + client->output_count) %
            LH_PROTOCOL_OUTPUT_QUEUE;
    client->output[index] = *message;
    ++client->output_count;
    return 0;
}

static int client_flush_output(LhProtocolClient *client)
{
    if (!client || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
    while (client->output_count) {
        const LhProtocolMessage *message =
            &client->output[client->output_head];
        ssize_t sent;

        do {
            sent = send(client->fd, message, sizeof(*message),
                        MSG_DONTWAIT | MSG_NOSIGNAL);
        } while (sent < 0 && errno == EINTR);
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        if (sent != (ssize_t)sizeof(*message)) {
            errno = EIO;
            return -1;
        }
        client->output_head = (client->output_head + 1) %
                              LH_PROTOCOL_OUTPUT_QUEUE;
        --client->output_count;
    }
    return 0;
}


int lh_protocol_queue_self_test(void)
{
    LhProtocolClient client;
    LhProtocolMessage message;
    int pair[2];
    size_t i;
    size_t last;

    memset(&client, 0, sizeof(client));
    client.fd = -1;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK |
                   SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    client.fd = pair[0];
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = 7;

    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 5;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = REL_Y;
    message.event_value = -2;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;

    message.event_code = REL_X;
    message.event_value = 7;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_code = REL_Y;
    message.event_value = 9;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    last = (client.output_head + client.output_count - 2) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_REL ||
        client.output[last].event_code != REL_X ||
        client.output[last].event_value != 12)
        goto fail;
    last = (client.output_head + client.output_count - 1) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_REL ||
        client.output[last].event_code != REL_Y ||
        client.output[last].event_value != 7)
        goto fail;

    message.event_kind = LH_INPUT_KEY;
    message.event_code = KEY_ENTER;
    errno = 0;
    if (client_queue_packet(&client, &message) == 0 ||
        errno != ENOBUFS || !client.disconnect_pending)
        goto fail;

    client.disconnect_pending = 0;
    client.output_head = 0;
    client.output_count = 0;
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = INT32_MAX;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE; ++i) {
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    if (client_queue_packet(&client, &message) != 0 ||
        client.output[client.output_head].event_value != INT32_MAX)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    client.disconnect_pending = 0;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 13;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_kind = LH_INPUT_KEY;
    message.event_code = KEY_ENTER;
    message.event_value = 1;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_kind = LH_INPUT_POINTER_REL;
    message.event_code = REL_X;
    message.event_value = 3;
    errno = 0;
    if (client_queue_packet(&client, &message) == 0 ||
        errno != ENOBUFS || !client.disconnect_pending)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    client.disconnect_pending = 0;
    for (i = 0; i < LH_PROTOCOL_OUTPUT_QUEUE - 2; ++i) {
        message.event_kind = LH_PROTOCOL_EVENT_FOCUS;
        message.event_code = (uint32_t)i;
        if (client_queue_packet(&client, &message) != 0)
            goto fail;
    }
    message.event_kind = LH_INPUT_POINTER_ABS;
    message.event_code = ABS_X;
    message.event_value = 100;
    message.event_time_us = 10;
    message.pointer_x = 100;
    message.pointer_y = 40;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = ABS_Y;
    message.event_value = 200;
    message.event_time_us = 11;
    message.pointer_x = 100;
    message.pointer_y = 200;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    message.event_code = ABS_X;
    message.event_value = 240;
    message.event_time_us = 20;
    message.pointer_x = 240;
    message.pointer_y = 200;
    if (client_queue_packet(&client, &message) != 0)
        goto fail;
    message.event_code = ABS_Y;
    message.event_value = 360;
    message.event_time_us = 21;
    message.pointer_x = 240;
    message.pointer_y = 360;
    if (client_queue_packet(&client, &message) != 0 ||
        client.output_count != LH_PROTOCOL_OUTPUT_QUEUE)
        goto fail;
    last = (client.output_head + client.output_count - 2) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_ABS ||
        client.output[last].event_code != ABS_X ||
        client.output[last].event_value != 240 ||
        client.output[last].event_time_us != 20 ||
        client.output[last].pointer_x != 240 ||
        client.output[last].pointer_y != 200)
        goto fail;
    last = (client.output_head + client.output_count - 1) %
           LH_PROTOCOL_OUTPUT_QUEUE;
    if (client.output[last].event_kind != LH_INPUT_POINTER_ABS ||
        client.output[last].event_code != ABS_Y ||
        client.output[last].event_value != 360 ||
        client.output[last].event_time_us != 21 ||
        client.output[last].pointer_x != 240 ||
        client.output[last].pointer_y != 360)
        goto fail;

    client.output_head = 0;
    client.output_count = 0;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_MOVE;
    message.window_id = 7;
    message.x = 14;
    if (client_queue_packet(&client, &message) != 0 ||
        client_flush_output(&client) != 0 ||
        client.output_count != 0)
        goto fail;
    {
        LhProtocolMessage received;
        ssize_t count = recv(pair[1], &received, sizeof(received), 0);
        if (count != (ssize_t)sizeof(received) ||
            received.type != LH_PROTOCOL_MOVE ||
            received.window_id != 7 || received.x != 14)
            goto fail;
    }

    close(pair[0]);
    close(pair[1]);
    return 0;

fail:
    close(pair[0]);
    close(pair[1]);
    return 1;
}
static int send_reply(LhProtocolClient *client,
                      const LhProtocolMessage *request,
                      int status, uint32_t window_id)
{
    LhProtocolMessage reply = *request;

    reply.status = status;
    reply.window_id = window_id;
    return client_queue_packet(client, &reply);
}
static int remove_stale_socket(const char *path)
{
    struct sockaddr_un address;
    struct stat before, after;
    int probe;
    int saved;

    if (lstat(path, &before) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISSOCK(before.st_mode) || before.st_uid != geteuid()) {
        errno = EEXIST;
        return -1;
    }

    probe = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (probe < 0)
        return -1;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (snprintf(address.sun_path, sizeof(address.sun_path), "%s",
                 path) >= (int)sizeof(address.sun_path)) {
        close(probe);
        errno = ENAMETOOLONG;
        return -1;
    }
    if (connect(probe, (struct sockaddr *)&address, sizeof(address)) == 0) {
        close(probe);
        errno = EADDRINUSE;
        return -1;
    }
    saved = errno;
    close(probe);
    if (saved != ECONNREFUSED && saved != ENOENT) {
        errno = saved;
        return -1;
    }

    if (lstat(path, &after) != 0)
        return errno == ENOENT ? 0 : -1;
    if (before.st_dev != after.st_dev || before.st_ino != after.st_ino ||
        !S_ISSOCK(after.st_mode) || after.st_uid != geteuid()) {
        errno = EAGAIN;
        return -1;
    }
    if (unlink(path) != 0 && errno != ENOENT)
        return -1;
    return 0;
}

int lh_protocol_server_open(LhProtocolServer *server)
{
    const char *runtime_dir;
    struct stat st;
    struct sockaddr_un address;
    int fd;
    int length;

    if (!server) {
        errno = EINVAL;
        return -1;
    }
    if (server->fd >= 0) {
        errno = EALREADY;
        return -1;
    }
    runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (!runtime_dir || !*runtime_dir) {
        errno = ENOENT;
        return -1;
    }
    if (lstat(runtime_dir, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077) != 0) {
        errno = EACCES;
        return -1;
    }

    length = snprintf(server->path, sizeof(server->path),
                      "%s/longhorn4011.sock", runtime_dir);
    if (length < 0 || (size_t)length >= sizeof(server->path)) {
        errno = ENAMETOOLONG;
        return -1;
    }

    if (remove_stale_socket(server->path) != 0)
        return -1;

    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (snprintf(address.sun_path, sizeof(address.sun_path), "%s",
                 server->path) >= (int)sizeof(address.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    server->owns_path = 1;
    if (chmod(server->path, 0600) != 0 ||
        listen(fd, LH_PROTOCOL_MAX_CLIENTS) != 0) {
        int saved = errno;
        close(fd);
        unlink(server->path);
        server->owns_path = 0;
        errno = saved;
        return -1;
    }
    server->fd = fd;
    return 0;
}

static int accept_clients(LhProtocolServer *server)
{
    for (;;) {
        struct ucred credentials;
        socklen_t credentials_size = sizeof(credentials);
        LhProtocolClient *slot = NULL;
        int fd = accept4(server->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        size_t i;

        if (fd < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED,
                       &credentials, &credentials_size) != 0 ||
            credentials.uid != geteuid()) {
            close(fd);
            continue;
        }
        for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
            if (server->clients[i].fd < 0) {
                slot = &server->clients[i];
                break;
            }
        }
        if (!slot) {
            close(fd);
            continue;
        }
        client_init(slot);
        slot->fd = fd;
        slot->uid = credentials.uid;
    }
}

static int receive_message(int fd, LhProtocolMessage *message,
                           int *received_fd)
{
    struct iovec vector;
    struct msghdr header;
    union {
        struct cmsghdr alignment;
        unsigned char bytes[CMSG_SPACE(sizeof(int) * 4)];
    } control;
    struct cmsghdr *cmsg;
    ssize_t received;
    unsigned int fd_count = 0;

    memset(&header, 0, sizeof(header));
    memset(&control, 0, sizeof(control));
    *received_fd = -1;
    vector.iov_base = message;
    vector.iov_len = sizeof(*message);
    header.msg_iov = &vector;
    header.msg_iovlen = 1;
    header.msg_control = control.bytes;
    header.msg_controllen = sizeof(control.bytes);
    received = recvmsg(fd, &header, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    if (received <= 0)
        return (int)received;

    for (cmsg = CMSG_FIRSTHDR(&header); cmsg;
         cmsg = CMSG_NXTHDR(&header, cmsg)) {
        size_t count, i;
        int *fds;

        if (cmsg->cmsg_level != SOL_SOCKET ||
            cmsg->cmsg_type != SCM_RIGHTS ||
            cmsg->cmsg_len < CMSG_LEN(sizeof(int)))
            continue;
        count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        fds = (int *)CMSG_DATA(cmsg);
        for (i = 0; i < count; ++i) {
            if (fd_count++ == 0)
                *received_fd = fds[i];
            else
                close(fds[i]);
        }
    }

    if (received != (ssize_t)sizeof(*message) ||
        (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || fd_count > 1) {
        if (*received_fd >= 0)
            close(*received_fd);
        *received_fd = -1;
        errno = EMSGSIZE;
        return -2;
    }
    return (int)received;
}

static int validate_message(const LhProtocolMessage *message)
{
    return message->magic == LH_PROTOCOL_MAGIC &&
           message->version == LH_PROTOCOL_VERSION &&
           message->status == 0;
}

static int handle_create(LhProtocolClient *client, LhCompositor *compositor,
                         const LhProtocolMessage *message, int memfd)
{
    struct stat st;
    uint64_t bytes;
    void *mapping;
    LhSurface *surface;
    uint32_t id;
    uint32_t y;

    if (client->window_id || memfd < 0 ||
        !memchr(message->title, '\0', sizeof(message->title)) ||
        !message->width || !message->height ||
        message->width > compositor->output.width ||
        message->height > compositor->output.height) {
        errno = EINVAL;
        return -1;
    }
    bytes = (uint64_t)message->width * message->height * sizeof(uint32_t);
    if (bytes > LH_PROTOCOL_MAX_SURFACE_BYTES || bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    if (fcntl(memfd, F_GET_SEALS) < 0 ||
        fcntl(memfd, F_ADD_SEALS,
              F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0)
        return -1;
    if (fstat(memfd, &st) != 0)
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size < bytes) {
        errno = EINVAL;
        return -1;
    }
    mapping = mmap(NULL, (size_t)bytes, PROT_READ, MAP_SHARED, memfd, 0);
    if (mapping == MAP_FAILED)
        return -1;
    if (lh_compositor_window_create(compositor, message->x, message->y,
                                    message->width, message->height,
                                    &id) != 0) {
        int saved = compositor->window_count >= LH_COMPOSITOR_MAX_WINDOWS
            ? ENOSPC : ENOMEM;
        munmap(mapping, (size_t)bytes);
        errno = saved;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, id);
    if (!surface) {
        (void)lh_compositor_window_destroy(compositor, id);
        munmap(mapping, (size_t)bytes);
        errno = EFAULT;
        return -1;
    }
    for (y = 0; y < message->height; ++y) {
        memcpy(surface->pixels + (size_t)y * surface->stride,
               (const uint32_t *)mapping + (size_t)y * message->width,
               (size_t)message->width * sizeof(uint32_t));
    }
    if (lh_compositor_window_damage(compositor, id,
                                    (LhRect){0, 0, message->width,
                                             message->height}) != 0) {
        (void)lh_compositor_window_destroy(compositor, id);
        munmap(mapping, (size_t)bytes);
        errno = EINVAL;
        return -1;
    }

    if (lh_compositor_window_set_title(compositor, id,
            message->title[0] ? message->title : "Application") != 0) {
        int saved = errno;
        (void)lh_compositor_window_destroy(compositor, id);
        (void)munmap(mapping, (size_t)bytes);
        errno = saved;
        return -1;
    }
    (void)lh_compositor_focus(compositor, id);
    client->memfd = memfd;
    client->pixels = mapping;
    client->map_size = (size_t)bytes;
    client->width = message->width;
    client->height = message->height;
    client->window_id = id;
    return 0;
}

static int handle_resize(LhProtocolClient *client,
                         LhCompositor *compositor,
                         const LhProtocolMessage *message, int memfd)
{
    struct stat st;
    uint64_t bytes;
    void *mapping;
    LhSurface *surface;
    uint32_t row;
    int32_t old_x, old_y, restore_x, restore_y;
    uint32_t old_width, old_height, restore_width, restore_height;
    uint32_t resize_action;

    if (!client->window_id || message->window_id != client->window_id ||
        memfd < 0 || !client->resize_pending ||
        message->x != client->pending_x ||
        message->y != client->pending_y ||
        message->width != client->pending_width ||
        message->height != client->pending_height) {
        errno = EINVAL;
        return -1;
    }
    if (message->width < LH_PROTOCOL_MIN_WIDTH ||
        message->height < LH_PROTOCOL_MIN_HEIGHT ||
        message->width > compositor->output.width ||
        message->height > compositor->output.height) {
        errno = ERANGE;
        return -1;
    }
    if ((uint64_t)message->width >
        LH_PROTOCOL_MAX_SURFACE_BYTES / sizeof(uint32_t) /
            message->height) {
        errno = EFBIG;
        return -1;
    }
    bytes = (uint64_t)message->width * message->height * sizeof(uint32_t);
    if (bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    resize_action = client->pending_resize_action;
    if (lh_compositor_window_get_geometry(
            compositor, client->window_id, &old_x, &old_y,
            &old_width, &old_height) != 0 ||
        old_width != client->width || old_height != client->height) {
        errno = EFAULT;
        return -1;
    }
    if (fcntl(memfd, F_GET_SEALS) < 0 ||
        fcntl(memfd, F_ADD_SEALS,
              F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0)
        return -1;
    if (fstat(memfd, &st) != 0)
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size != bytes) {
        errno = EINVAL;
        return -1;
    }
    mapping = mmap(NULL, (size_t)bytes, PROT_READ, MAP_SHARED, memfd, 0);
    if (mapping == MAP_FAILED)
        return -1;

    if (resize_action == LH_PROTOCOL_RESIZE_MAXIMIZE) {
        if (lh_compositor_window_maximize(
                compositor, client->window_id, message->x, message->y,
                message->width, message->height) != 0) {
            int saved = errno;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else if (resize_action == LH_PROTOCOL_RESIZE_RESTORE) {
        if (lh_compositor_window_get_restore_geometry(
                compositor, client->window_id, &restore_x, &restore_y,
                &restore_width, &restore_height) != 0 ||
            restore_x != message->x || restore_y != message->y ||
            restore_width != message->width ||
            restore_height != message->height ||
            lh_compositor_window_restore(
                compositor, client->window_id) != 0) {
            int saved = errno ? errno : EINVAL;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else if (resize_action == LH_PROTOCOL_RESIZE_NORMAL) {
        if (lh_compositor_window_resize(compositor, client->window_id,
                                        message->x, message->y,
                                        message->width, message->height) != 0) {
            int saved = errno;
            munmap(mapping, (size_t)bytes);
            errno = saved;
            return -1;
        }
    } else {
        munmap(mapping, (size_t)bytes);
        errno = EPROTO;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, client->window_id);
    if (!surface || surface->width != message->width ||
        surface->height != message->height) {
        if (resize_action == LH_PROTOCOL_RESIZE_MAXIMIZE)
            (void)lh_compositor_window_restore(compositor, client->window_id);
        else if (resize_action == LH_PROTOCOL_RESIZE_RESTORE)
            (void)lh_compositor_window_maximize(
                compositor, client->window_id, old_x, old_y,
                old_width, old_height);
        else
            (void)lh_compositor_window_resize(
                compositor, client->window_id, old_x, old_y,
                old_width, old_height);
        munmap(mapping, (size_t)bytes);
        errno = EFAULT;
        return -1;
    }
    for (row = 0; row < message->height; ++row) {
        memcpy(surface->pixels + (size_t)row * surface->stride,
               (const uint32_t *)mapping + (size_t)row * message->width,
               (size_t)message->width * sizeof(uint32_t));
    }
    /*
     * The compositor resize operation already damaged the complete old and
     * new window bounds. The pixels copied above are visible on that damage.
     */

    {
        const uint32_t *old_pixels = client->pixels;
        size_t old_size = client->map_size;
        int old_memfd = client->memfd;

        client->pixels = mapping;
        client->map_size = (size_t)bytes;
        client->memfd = memfd;
        client->width = message->width;
        client->height = message->height;
        client->resize_pending = 0;
        client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
        client->pending_x = 0;
        client->pending_y = 0;
        client->pending_width = 0;
        client->pending_height = 0;
        if (old_pixels && old_size)
            (void)munmap((void *)old_pixels, old_size);
        if (old_memfd >= 0)
            close(old_memfd);
    }
    return 0;
}

static int handle_present(LhProtocolClient *client, LhCompositor *compositor,
                          const LhProtocolMessage *message)
{
    LhSurface *surface;
    int64_t right = (int64_t)message->damage.x + message->damage.width;
    int64_t bottom = (int64_t)message->damage.y + message->damage.height;
    uint32_t y;

    if (!client->window_id || message->window_id != client->window_id ||
        message->damage.x < 0 || message->damage.y < 0 ||
        right > client->width || bottom > client->height) {
        errno = EINVAL;
        return -1;
    }
    surface = lh_compositor_window_surface(compositor, client->window_id);
    if (!surface) {
        errno = EFAULT;
        return -1;
    }
    for (y = (uint32_t)message->damage.y;
         y < (uint32_t)bottom; ++y) {
        memcpy(surface->pixels + (size_t)y * surface->stride +
                   (uint32_t)message->damage.x,
               client->pixels + (size_t)y * client->width +
                   (uint32_t)message->damage.x,
               (size_t)message->damage.width * sizeof(uint32_t));
    }
    return lh_compositor_window_damage(compositor, client->window_id,
                                       message->damage);
}

static int handle_client_message(LhProtocolServer *server,
                                 LhProtocolClient *client,
                                 LhCompositor *compositor)
{
    LhProtocolMessage message;
    int received_fd = -1;
    int rc = receive_message(client->fd, &message, &received_fd);
    int status = 0;

    if (rc == 0)
        return 1;
    if (rc == -1) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return 0;
        return 1;
    }
    if (rc < 0 || !validate_message(&message)) {
        if (received_fd >= 0)
            close(received_fd);
        return 1;
    }

    if (message.type == LH_PROTOCOL_CREATE) {
        if (received_fd < 0) {
            status = -EINVAL;
        } else if (message.window_id != 0) {
            close(received_fd);
            status = -EINVAL;
        } else if (handle_create(client, compositor, &message,
                                 received_fd) != 0) {
            status = -errno;
            close(received_fd);
        } else {
            received_fd = -1;
        }
    } else if (message.type == LH_PROTOCOL_RESIZE) {
        if (received_fd < 0) {
            status = -EINVAL;
        } else if (handle_resize(client, compositor, &message,
                                 received_fd) != 0) {
            status = -errno;
            close(received_fd);
        } else {
            received_fd = -1;
        }
    } else {
        if (received_fd >= 0) {
            close(received_fd);
            status = -EINVAL;
        } else if (message.type == LH_PROTOCOL_PRESENT) {
            if (handle_present(client, compositor, &message) != 0)
                status = -errno;
        } else if (message.type == LH_PROTOCOL_MOVE) {
            if (!client->window_id ||
                message.window_id != client->window_id ||
                lh_compositor_window_move(compositor, client->window_id,
                                          message.x, message.y) != 0)
                status = -EINVAL;
        } else if (message.type == LH_PROTOCOL_TITLE) {
            if (!client->window_id ||
                message.window_id != client->window_id ||
                !memchr(message.title, '\0', sizeof(message.title))) {
                status = -EINVAL;
            } else if (lh_compositor_window_set_title(
                           compositor, client->window_id,
                           message.title) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_OPACITY) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (message.opacity > UINT8_MAX) {
                status = -ERANGE;
            } else if (lh_compositor_window_set_opacity(
                           compositor, client->window_id,
                           message.opacity) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_PIXEL_FORMAT) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (lh_compositor_window_set_pixel_format(
                           compositor, client->window_id,
                           message.pixel_format) != 0) {
                status = -errno;
            }
        } else if (message.type == LH_PROTOCOL_CLIPBOARD_SET) {
            if (message.window_id != client->window_id) {
                status = -EINVAL;
            } else if (message.clipboard_length >=
                           sizeof(message.clipboard_text) ||
                       message.clipboard_text[message.clipboard_length] != '\0' ||
                       memchr(message.clipboard_text, '\0',
                              message.clipboard_length) != NULL) {
                status = -EINVAL;
            } else if (!clipboard_utf8_valid(
                           (const unsigned char *)message.clipboard_text,
                           message.clipboard_length)) {
                status = -EILSEQ;
            } else {
                server->clipboard_length = message.clipboard_length;
                memcpy(server->clipboard_text, message.clipboard_text,
                       server->clipboard_length + 1);
                ++server->clipboard_generation;
                if (!server->clipboard_generation)
                    ++server->clipboard_generation;
                clipboard_notify_clients(server, client);
            }
        } else if (message.type == LH_PROTOCOL_CLIPBOARD_GET) {
            if (message.window_id != client->window_id) {
                status = -EINVAL;
            } else {
                message.clipboard_length =
                    (uint32_t)server->clipboard_length;
                memset(message.clipboard_text, 0,
                       sizeof(message.clipboard_text));
                memcpy(message.clipboard_text, server->clipboard_text,
                       server->clipboard_length + 1);
            }
        } else if (message.type == LH_PROTOCOL_DESTROY) {
            if (!client->window_id ||
                message.window_id != client->window_id) {
                status = -EINVAL;
            } else {
                if (client->window_id)
                    (void)lh_compositor_window_destroy(compositor,
                                                       client->window_id);
                client->window_id = 0;
                if (client->pixels && client->map_size)
                    (void)munmap((void *)client->pixels, client->map_size);
                if (client->memfd >= 0)
                    close(client->memfd);
                client->pixels = NULL;
                client->memfd = -1;
                client->map_size = 0;
                client->width = 0;
                client->height = 0;
                client->resize_pending = 0;
                client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
                client->pending_x = 0;
                client->pending_y = 0;
                client->pending_width = 0;
                client->pending_height = 0;
            }
        } else {
            status = -EINVAL;
        }
    }

    if (message.type != LH_PROTOCOL_CLIPBOARD_GET || status != 0) {
        message.clipboard_length = 0;
        memset(message.clipboard_text, 0, sizeof(message.clipboard_text));
    }
    if (send_reply(client, &message, status, client->window_id) != 0)
        return 1;
    return 0;
}

static LhProtocolClient *client_for_window(LhProtocolServer *server,
                                                   uint32_t window_id)
{
    size_t i;

    if (!server || !window_id)
        return NULL;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        if (server->clients[i].fd >= 0 &&
            server->clients[i].window_id == window_id)
            return &server->clients[i];
    }
    return NULL;
}

static int send_window_event(LhProtocolServer *server,
                             LhCompositor *compositor,
                             uint32_t window_id, uint32_t kind,
                             uint32_t code, int32_t value, int64_t time_us,
                             int32_t pointer_x, int32_t pointer_y)
{
    LhProtocolClient *client = client_for_window(server, window_id);
    LhProtocolMessage message;

    (void)compositor;
    if (!client)
        return 0;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = window_id;
    message.event_kind = kind;
    message.event_code = code;
    message.event_value = value;
    message.event_time_us = time_us;
    message.pointer_x = pointer_x;
    message.pointer_y = pointer_y;
    return client_queue_packet(client, &message);
}

int lh_protocol_server_sync_focus(LhProtocolServer *server,
                                  LhCompositor *compositor)
{
    uint32_t old_id, new_id;

    if (!server || !compositor)
        return -1;
    old_id = server->focused_window_id;
    new_id = compositor->focused_id;
    if (old_id == new_id)
        return 0;
    server->focused_window_id = new_id;
    if (old_id)
        (void)send_window_event(server, compositor, old_id,
                                LH_PROTOCOL_EVENT_FOCUS, 0, 0, 0, 0, 0);
    if (new_id)
        (void)send_window_event(server, compositor, new_id,
                                LH_PROTOCOL_EVENT_FOCUS, 0, 1, 0, 0, 0);
    if (server->focused_window_id != compositor->focused_id)
        server->focused_window_id = compositor->focused_id;
    return 0;
}

int lh_protocol_server_send_input(LhProtocolServer *server,
                                  LhCompositor *compositor,
                                  const LhInputEvent *event,
                                  int32_t pointer_x, int32_t pointer_y)
{
    if (!server || !compositor || !event)
        return -1;
    (void)lh_protocol_server_sync_focus(server, compositor);
    if (!compositor->focused_id)
        return 0;
    return send_window_event(server, compositor, compositor->focused_id,
                             (uint32_t)event->kind, event->code,
                             event->value, event->time_us,
                             pointer_x, pointer_y);
}

int lh_protocol_server_send_input_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, const LhInputEvent *event,
    int32_t pointer_x, int32_t pointer_y)
{
    if (!server || !compositor || !window_id || !event) {
        errno = EINVAL;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             (uint32_t)event->kind, event->code,
                             event->value, event->time_us,
                             pointer_x, pointer_y);
}

int lh_protocol_server_send_text(LhProtocolServer *server,
                                 LhCompositor *compositor,
                                 uint32_t codepoint)
{
    if (!server || !compositor || codepoint < 0x20 ||
        codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        errno = EINVAL;
        return -1;
    }
    (void)lh_protocol_server_sync_focus(server, compositor);
    if (!compositor->focused_id)
        return 0;
    return send_window_event(server, compositor, compositor->focused_id,
                             LH_PROTOCOL_EVENT_TEXT, codepoint, 1, 0, 0, 0);
}

int lh_protocol_server_send_text_to_window(
    LhProtocolServer *server, LhCompositor *compositor,
    uint32_t window_id, uint32_t codepoint)
{
    if (!server || !compositor || !window_id || codepoint < 0x20 ||
        codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        errno = EINVAL;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             LH_PROTOCOL_EVENT_TEXT, codepoint, 1, 0, 0, 0);
}

int lh_protocol_server_request_resize(LhProtocolServer *server,
                                      LhCompositor *compositor,
                                      uint32_t window_id, int32_t x,
                                      int32_t y, uint32_t width,
                                      uint32_t height)
{
    LhProtocolClient *client;
    LhProtocolMessage message;
    int64_t right = (int64_t)x + width;
    int64_t bottom = (int64_t)y + height;

    if (!server || !compositor || !window_id || x < 0 || y < 0 ||
        width < LH_PROTOCOL_MIN_WIDTH ||
        height < LH_PROTOCOL_MIN_HEIGHT ||
        width > compositor->output.width ||
        height > compositor->output.height ||
        right > compositor->output.width ||
        bottom > compositor->output.height) {
        errno = EINVAL;
        return -1;
    }
    client = client_for_window(server, window_id);
    if (!client) {
        errno = ENOENT;
        return -1;
    }
    if (client->resize_pending) {
        errno = EBUSY;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = window_id;
    message.event_kind = LH_PROTOCOL_EVENT_RESIZE;
    message.x = x;
    message.y = y;
    message.width = width;
    message.height = height;
    if (client_queue_packet(client, &message) != 0)
        return -1;

    client->resize_pending = 1;
    client->pending_resize_action = LH_PROTOCOL_RESIZE_NORMAL;
    client->pending_x = x;
    client->pending_y = y;
    client->pending_width = width;
    client->pending_height = height;
    return 0;
}

int lh_protocol_server_request_toggle_maximize(
    LhProtocolServer *server, LhCompositor *compositor, uint32_t window_id,
    int32_t maximize_x, int32_t maximize_y,
    uint32_t maximize_width, uint32_t maximize_height)
{
    LhProtocolClient *client;
    int maximized;
    int32_t x, y;
    uint32_t width, height;
    uint32_t action;

    if (!server || !compositor || !window_id) {
        errno = EINVAL;
        return -1;
    }
    client = client_for_window(server, window_id);
    if (!client) {
        errno = ENOENT;
        return -1;
    }
    if (client->resize_pending) {
        errno = EBUSY;
        return -1;
    }
    maximized = lh_compositor_window_is_maximized(compositor, window_id);
    if (maximized < 0)
        return -1;
    if (maximized) {
        if (lh_compositor_window_get_restore_geometry(
                compositor, window_id, &x, &y, &width, &height) != 0)
            return -1;
        action = LH_PROTOCOL_RESIZE_RESTORE;
    } else {
        x = maximize_x;
        y = maximize_y;
        width = maximize_width;
        height = maximize_height;
        action = LH_PROTOCOL_RESIZE_MAXIMIZE;
    }
    if (lh_protocol_server_request_resize(server, compositor, window_id,
                                          x, y, width, height) != 0)
        return -1;
    client->pending_resize_action = action;
    return 0;
}

int lh_protocol_server_request_close(LhProtocolServer *server,
                                     LhCompositor *compositor,
                                     uint32_t window_id)
{
    if (!server || !compositor || !window_id) {
        errno = EINVAL;
        return -1;
    }
    if (!client_for_window(server, window_id)) {
        errno = ENOENT;
        return -1;
    }
    return send_window_event(server, compositor, window_id,
                             LH_PROTOCOL_EVENT_CLOSE, 0, 1, 0, 0, 0);
}

int lh_protocol_server_dispatch(LhProtocolServer *server,
                                LhCompositor *compositor)
{
    struct pollfd fds[1 + LH_PROTOCOL_MAX_CLIENTS];
    size_t map[LH_PROTOCOL_MAX_CLIENTS];
    nfds_t count = 0;
    nfds_t i;
    int ready;

    if (!server || !compositor)
        return 0;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        LhProtocolClient *client = &server->clients[i];
        if (client->fd >= 0 && client->disconnect_pending)
            client_release(client, compositor, 1);
    }
    if (server->fd < 0)
        return 0;
    fds[count++] = (struct pollfd){.fd = server->fd, .events = POLLIN};
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i) {
        if (server->clients[i].fd >= 0) {
            fds[count] = (struct pollfd){
                .fd = server->clients[i].fd,
                .events = (short)(POLLIN |
                    (server->clients[i].output_count ? POLLOUT : 0))
            };
            map[count - 1] = i;
            ++count;
        }
    }
    do {
        ready = poll(fds, count, 0);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0)
        return -1;
    if (ready == 0) {
        (void)lh_protocol_server_sync_focus(server, compositor);
        return 0;
    }

    if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        errno = EIO;
        return -1;
    }
    if (fds[0].revents & POLLIN) {
        if (accept_clients(server) != 0)
            return -1;
    }
    for (i = 1; i < count; ++i) {
        LhProtocolClient *client = &server->clients[map[i - 1]];
        int close_client = 0;

        if (client->fd < 0)
            continue;
        if (fds[i].revents & POLLIN)
            close_client = handle_client_message(server, client, compositor);
        if (!close_client && client->fd >= 0 &&
            ((fds[i].revents & POLLOUT) || client->output_count) &&
            client_flush_output(client) != 0)
            close_client = 1;
        if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
            close_client = 1;
        if (close_client)
            client_release(client, compositor, 1);
    }
    (void)lh_protocol_server_sync_focus(server, compositor);
    return ready;
}

void lh_protocol_server_close(LhProtocolServer *server,
                              LhCompositor *compositor)
{
    size_t i;

    if (!server)
        return;
    for (i = 0; i < LH_PROTOCOL_MAX_CLIENTS; ++i)
        client_release(&server->clients[i], compositor, 1);
    if (server->fd >= 0)
        close(server->fd);
    if (server->owns_path && server->path[0])
        unlink(server->path);
    lh_protocol_server_init(server);
}

int lh_protocol_overflow_self_test(void)
{
    LhCompositor compositor;
    LhProtocolServer server;
    uint32_t window_id = 0;
    int client_pair[2] = {-1, -1};
    int result = 1;

    memset(&compositor, 0, sizeof(compositor));
    lh_protocol_server_init(&server);
    if (lh_compositor_init(&compositor, 32, 24, 0) != 0)
        goto done;
    if (lh_compositor_window_create(&compositor, 2, 3, 8, 6,
                                    &window_id) != 0)
        goto done;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC,
                   0, client_pair) != 0)
        goto done;
    server.clients[0].fd = client_pair[0];
    client_pair[0] = -1;
    server.clients[0].window_id = window_id;
    server.clients[0].disconnect_pending = 1;

    if (lh_protocol_server_dispatch(&server, &compositor) != 0 ||
        server.clients[0].fd >= 0 ||
        server.clients[0].window_id != 0 ||
        compositor.window_count != 0 ||
        compositor.focused_id != 0)
        goto done;
    result = 0;

done:
    lh_protocol_server_close(&server, &compositor);
    lh_compositor_destroy(&compositor);
    if (client_pair[0] >= 0)
        close(client_pair[0]);
    if (client_pair[1] >= 0)
        close(client_pair[1]);
    return result;
}
