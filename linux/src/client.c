#include "lh_client.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <poll.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void client_init(LhClient *client)
{
    memset(client, 0, sizeof(*client));
    client->fd = -1;
    client->memfd = -1;
}

static void client_release_local(LhClient *client)
{
    if (!client)
        return;
    if (client->pixels && client->map_size)
        (void)munmap(client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    if (client->fd >= 0)
        close(client->fd);
    client_init(client);
}

static int64_t monotonic_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    return (int64_t)now.tv_sec * INT64_C(1000) +
           (int64_t)now.tv_nsec / INT64_C(1000000);
}

static int wait_fd(int fd, short events, int64_t deadline)
{
    struct pollfd descriptor;

    descriptor.fd = fd;
    descriptor.events = events;
    descriptor.revents = 0;
    for (;;) {
        int timeout = -1;
        int64_t now;
        int ready;

        if (deadline >= 0) {
            now = monotonic_ms();
            if (now < 0)
                return -1;
            if (now >= deadline) {
                errno = ETIMEDOUT;
                return 0;
            }
            if (deadline - now > INT_MAX)
                timeout = INT_MAX;
            else
                timeout = (int)(deadline - now);
        }
        ready = poll(&descriptor, 1, timeout);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0)
            return ready;
        if (descriptor.revents & (POLLERR | POLLNVAL)) {
            errno = ECONNRESET;
            return -1;
        }
        if (descriptor.revents & events)
            return 1;
        if (descriptor.revents & POLLHUP) {
            errno = ECONNRESET;
            return -1;
        }
    }
}

static int receive_packet(int fd, LhProtocolMessage *message,
                          int64_t deadline)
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

    {
        int ready = wait_fd(fd, POLLIN, deadline);
        if (ready <= 0) {
            if (ready == 0 && deadline >= 0)
                errno = ETIMEDOUT;
            return -1;
        }
    }
    memset(&header, 0, sizeof(header));
    memset(&control, 0, sizeof(control));
    vector.iov_base = message;
    vector.iov_len = sizeof(*message);
    header.msg_iov = &vector;
    header.msg_iovlen = 1;
    header.msg_control = control.bytes;
    header.msg_controllen = sizeof(control.bytes);
    do {
        received = recvmsg(fd, &header, MSG_CMSG_CLOEXEC | MSG_TRUNC);
    } while (received < 0 && errno == EINTR);
    if (received < 0)
        return -1;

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
            close(fds[i]);
            ++fd_count;
        }
    }
    if (received != (ssize_t)sizeof(*message) ||
        (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) || fd_count != 0) {
        errno = EPROTO;
        return -1;
    }
    return 0;
}

static int queue_event(LhClient *client,
                       const LhProtocolMessage *message)
{
    size_t index;

    if (client->event_count == sizeof(client->events) / sizeof(client->events[0])) {
        errno = ENOBUFS;
        return -1;
    }
    index = (client->event_head + client->event_count) %
            (sizeof(client->events) / sizeof(client->events[0]));
    client->events[index] = (LhProtocolEvent){
        .kind = message->event_kind,
        .code = message->event_code,
        .value = message->event_value,
        .time_us = message->event_time_us,
        .pointer_x = message->pointer_x,
        .pointer_y = message->pointer_y,
        .x = message->x,
        .y = message->y,
        .width = message->width,
        .height = message->height
    };
    ++client->event_count;
    return 0;
}

static int transact(LhClient *client, LhProtocolMessage *message,
                    int send_fd)
{
    struct iovec vector;
    struct msghdr header;
    union {
        struct cmsghdr alignment;
        unsigned char bytes[CMSG_SPACE(sizeof(int))];
    } control;
    ssize_t sent;
    uint32_t expected_type;
    int64_t now;
    int64_t deadline;

    if (!client || !message || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
    now = monotonic_ms();
    if (now < 0)
        return -1;
    deadline = now + 5000;
    expected_type = message->type;
    memset(&header, 0, sizeof(header));
    memset(&control, 0, sizeof(control));
    vector.iov_base = message;
    vector.iov_len = sizeof(*message);
    header.msg_iov = &vector;
    header.msg_iovlen = 1;

    if (send_fd >= 0) {
        struct cmsghdr *cmsg;
        header.msg_control = control.bytes;
        header.msg_controllen = sizeof(control.bytes);
        cmsg = CMSG_FIRSTHDR(&header);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cmsg), &send_fd, sizeof(send_fd));
    }

    {
        int ready = wait_fd(client->fd, POLLOUT, deadline);
        if (ready <= 0) {
            int saved = ready == 0 ? ETIMEDOUT : errno;
            close(client->fd);
            client->fd = -1;
            errno = saved;
            return -1;
        }
    }
    do {
        sent = sendmsg(client->fd, &header, MSG_NOSIGNAL | MSG_DONTWAIT);
    } while (sent < 0 && errno == EINTR);
    if (sent != (ssize_t)sizeof(*message)) {
        int saved = sent >= 0 ? EIO : errno;
        close(client->fd);
        client->fd = -1;
        errno = saved;
        return -1;
    }

    for (;;) {
        if (receive_packet(client->fd, message, deadline) != 0) {
            int saved = errno;
            if (saved == ETIMEDOUT || saved == ECONNRESET ||
                saved == EPROTO) {
                close(client->fd);
                client->fd = -1;
            }
            errno = saved;
            return -1;
        }
        if (message->magic != LH_PROTOCOL_MAGIC ||
            message->version != LH_PROTOCOL_VERSION) {
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        if (message->type == LH_PROTOCOL_EVENT) {
            if (message->window_id != client->window_id) {
                close(client->fd);
                client->fd = -1;
                errno = EPROTO;
                return -1;
            }
            if (queue_event(client, message) != 0) {
                int saved = errno;
                close(client->fd);
                client->fd = -1;
                errno = saved;
                return -1;
            }
            continue;
        }
        if (message->type != expected_type) {
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        break;
    }
    if (message->status < 0) {
        errno = -message->status;
        return -1;
    }
    if ((expected_type == LH_PROTOCOL_CREATE && !message->window_id) ||
        (expected_type == LH_PROTOCOL_DESTROY && message->window_id != 0) ||
        (expected_type != LH_PROTOCOL_CREATE &&
         expected_type != LH_PROTOCOL_DESTROY &&
         message->window_id != client->window_id)) {
        errno = EPROTO;
        return -1;
    }
    return 0;
}

int lh_client_transport_self_test(void)
{
    LhClient client;
    LhProtocolMessage message;
    int pair[2];
    int pipefd[2];
    size_t i;

    memset(&client, 0, sizeof(client));
    client.fd = -1;
    client.memfd = -1;

    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    client.fd = pair[0];
    client.window_id = 9;
    errno = 0;
    if (transact(&client, &(LhProtocolMessage){
            .magic = LH_PROTOCOL_MAGIC,
            .version = LH_PROTOCOL_VERSION,
            .type = LH_PROTOCOL_MOVE,
            .window_id = 9
        }, -1) == 0 || errno != ETIMEDOUT || client.fd >= 0)
        goto fail_timeout;
    close(pair[1]);

    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    client.fd = pair[0];
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = 9;
    {
        unsigned char oversized[sizeof(message) + 8];
        memset(oversized, 0, sizeof(oversized));
        memcpy(oversized, &message, sizeof(message));
        if (send(pair[1], oversized, sizeof(oversized), 0) !=
            (ssize_t)sizeof(oversized))
            goto fail_packet;
    }
    errno = 0;
    if (receive_packet(client.fd, &message, monotonic_ms() + 1000) == 0 ||
        errno != EPROTO)
        goto fail_packet;
    close(pair[0]);
    close(pair[1]);

    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    if (pipe(pipefd) != 0)
        goto fail_ancillary;
    client.fd = pair[0];
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = 9;
    {
        struct iovec vector;
        struct msghdr header;
        union {
            struct cmsghdr alignment;
            unsigned char bytes[CMSG_SPACE(sizeof(int))];
        } control;
        struct cmsghdr *cmsg;
        memset(&header, 0, sizeof(header));
        memset(&control, 0, sizeof(control));
        vector.iov_base = &message;
        vector.iov_len = sizeof(message);
        header.msg_iov = &vector;
        header.msg_iovlen = 1;
        header.msg_control = control.bytes;
        header.msg_controllen = sizeof(control.bytes);
        cmsg = CMSG_FIRSTHDR(&header);
        cmsg->cmsg_level = SOL_SOCKET;
        cmsg->cmsg_type = SCM_RIGHTS;
        cmsg->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cmsg), &pipefd[0], sizeof(int));
        if (sendmsg(pair[1], &header, 0) != (ssize_t)sizeof(message))
            goto fail_ancillary;
    }
    errno = 0;
    if (receive_packet(client.fd, &message, monotonic_ms() + 1000) == 0 ||
        errno != EPROTO)
        goto fail_ancillary;
    close(pipefd[0]);
    close(pipefd[1]);
    close(pair[0]);
    close(pair[1]);

    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0)
        return 1;
    client.fd = pair[0];
    client.window_id = 9;
    for (i = 0; i < sizeof(client.events) / sizeof(client.events[0]); ++i) {
        LhProtocolMessage queued;
        memset(&queued, 0, sizeof(queued));
        queued.type = LH_PROTOCOL_EVENT;
        queued.event_kind = LH_INPUT_KEY;
        if (queue_event(&client, &queued) != 0)
            goto fail_overflow;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_EVENT;
    message.window_id = client.window_id;
    if (send(pair[1], &message, sizeof(message), 0) !=
        (ssize_t)sizeof(message))
        goto fail_overflow;
    errno = 0;
    if (transact(&client, &(LhProtocolMessage){
            .magic = LH_PROTOCOL_MAGIC,
            .version = LH_PROTOCOL_VERSION,
            .type = LH_PROTOCOL_MOVE,
            .window_id = client.window_id
        }, -1) == 0 || errno != ENOBUFS || client.fd >= 0)
        goto fail_overflow;
    close(pair[1]);
    return 0;

fail_overflow:
    if (client.fd >= 0)
        close(client.fd);
    close(pair[1]);
    return 1;

fail_ancillary:
    close(pipefd[0]);
    close(pipefd[1]);
    close(pair[0]);
    close(pair[1]);
    return 1;
fail_packet:
    close(pair[0]);
    close(pair[1]);
    return 1;
fail_timeout:
    if (client.fd >= 0)
        close(client.fd);
    close(pair[1]);
    return 1;
}

int lh_client_connect(LhClient *client)
{
    const char *runtime_dir;
    struct sockaddr_un address;
    char path[LH_PROTOCOL_PATH_SIZE];
    int fd;

    if (!client) {
        errno = EINVAL;
        return -1;
    }
    client_init(client);
    runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (!runtime_dir || !*runtime_dir) {
        errno = ENOENT;
        return -1;
    }
    if (snprintf(path, sizeof(path), "%s/longhorn4011.sock",
                 runtime_dir) >= (int)sizeof(path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    if (snprintf(address.sun_path, sizeof(address.sun_path), "%s",
                 path) >= (int)sizeof(address.sun_path)) {
        close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }
    client->fd = fd;
    return 0;
}

int lh_client_window_create(LhClient *client, int32_t x, int32_t y,
                            uint32_t width, uint32_t height)
{
    LhProtocolMessage message;
    uint64_t bytes;
    int memfd;
    void *mapping;

    if (!client || client->fd < 0 || client->window_id ||
        !width || !height) {
        errno = EINVAL;
        return -1;
    }
    if ((uint64_t)width >
        LH_PROTOCOL_MAX_SURFACE_BYTES / sizeof(uint32_t) / height) {
        errno = EFBIG;
        return -1;
    }
    bytes = (uint64_t)width * height * sizeof(uint32_t);
    if (bytes > LH_PROTOCOL_MAX_SURFACE_BYTES || bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    memfd = memfd_create("longhorn4011-surface",
                         MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (memfd < 0)
        return -1;
    if (ftruncate(memfd, (off_t)bytes) != 0) {
        int saved = errno;
        close(memfd);
        errno = saved;
        return -1;
    }
    mapping = mmap(NULL, (size_t)bytes, PROT_READ | PROT_WRITE,
                   MAP_SHARED, memfd, 0);
    if (mapping == MAP_FAILED) {
        int saved = errno;
        close(memfd);
        errno = saved;
        return -1;
    }
    memset(mapping, 0, (size_t)bytes);

    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_CREATE;
    message.x = x;
    message.y = y;
    message.width = width;
    message.height = height;
    (void)snprintf(message.title, sizeof(message.title), "%s", "Application");
    if (transact(client, &message, memfd) != 0) {
        int saved = errno;
        (void)munmap(mapping, (size_t)bytes);
        close(memfd);
        errno = saved;
        return -1;
    }

    client->memfd = memfd;
    client->pixels = mapping;
    client->map_size = (size_t)bytes;
    client->width = width;
    client->height = height;
    client->window_id = message.window_id;
    return 0;
}

int lh_client_window_resize(LhClient *client, int32_t x, int32_t y,
                            uint32_t width, uint32_t height)
{
    LhProtocolMessage message;
    uint64_t bytes;
    uint32_t copy_width, copy_height, row;
    int new_memfd;
    void *new_mapping;

    if (!client || client->fd < 0 || !client->window_id ||
        client->memfd < 0 || !client->pixels ||
        width < LH_PROTOCOL_MIN_WIDTH || height < LH_PROTOCOL_MIN_HEIGHT) {
        errno = EINVAL;
        return -1;
    }
    if ((uint64_t)width >
        LH_PROTOCOL_MAX_SURFACE_BYTES / sizeof(uint32_t) / height) {
        errno = EFBIG;
        return -1;
    }
    bytes = (uint64_t)width * height * sizeof(uint32_t);
    if (bytes > LH_PROTOCOL_MAX_SURFACE_BYTES || bytes > SIZE_MAX) {
        errno = EFBIG;
        return -1;
    }
    new_memfd = memfd_create("longhorn4011-surface",
                             MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (new_memfd < 0)
        return -1;
    if (ftruncate(new_memfd, (off_t)bytes) != 0) {
        int saved = errno;
        close(new_memfd);
        errno = saved;
        return -1;
    }
    new_mapping = mmap(NULL, (size_t)bytes, PROT_READ | PROT_WRITE,
                       MAP_SHARED, new_memfd, 0);
    if (new_mapping == MAP_FAILED) {
        int saved = errno;
        close(new_memfd);
        errno = saved;
        return -1;
    }
    memset(new_mapping, 0, (size_t)bytes);
    copy_width = client->width < width ? client->width : width;
    copy_height = client->height < height ? client->height : height;
    for (row = 0; row < copy_height; ++row) {
        memcpy((uint32_t *)new_mapping + (size_t)row * width,
               client->pixels + (size_t)row * client->width,
               (size_t)copy_width * sizeof(uint32_t));
    }

    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_RESIZE;
    message.window_id = client->window_id;
    message.x = x;
    message.y = y;
    message.width = width;
    message.height = height;
    if (transact(client, &message, new_memfd) != 0) {
        int saved = errno;
        (void)munmap(new_mapping, (size_t)bytes);
        close(new_memfd);
        errno = saved;
        return -1;
    }

    if (client->pixels && client->map_size)
        (void)munmap(client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    client->memfd = new_memfd;
    client->pixels = new_mapping;
    client->map_size = (size_t)bytes;
    client->width = width;
    client->height = height;
    return 0;
}

int lh_client_present(LhClient *client, LhRect damage)
{
    LhProtocolMessage message;
    int64_t right = (int64_t)damage.x + damage.width;
    int64_t bottom = (int64_t)damage.y + damage.height;

    if (!client || !client->window_id || damage.x < 0 || damage.y < 0 ||
        right > client->width || bottom > client->height) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_PRESENT;
    message.window_id = client->window_id;
    message.damage = damage;
    return transact(client, &message, -1);
}

int lh_client_set_title(LhClient *client, const char *title)
{
    LhProtocolMessage message;
    size_t length = 0;

    if (!client || !client->window_id || !title) {
        errno = EINVAL;
        return -1;
    }
    while (title[length] && length < sizeof(message.title))
        ++length;
    if (length == sizeof(message.title)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_TITLE;
    message.window_id = client->window_id;
    memcpy(message.title, title, length + 1);
    return transact(client, &message, -1);
}

int lh_client_set_opacity(LhClient *client, uint32_t opacity)
{
    LhProtocolMessage message;

    if (!client || !client->window_id) {
        errno = EINVAL;
        return -1;
    }
    if (opacity > UINT8_MAX) {
        errno = ERANGE;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_OPACITY;
    message.window_id = client->window_id;
    message.opacity = opacity;
    return transact(client, &message, -1);
}

int lh_client_set_pixel_format(LhClient *client, uint32_t format)
{
    LhProtocolMessage message;

    if (!client || !client->window_id) {
        errno = EINVAL;
        return -1;
    }
    if (format != LH_PIXEL_FORMAT_XRGB32 &&
        format != LH_PIXEL_FORMAT_ARGB32) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_PIXEL_FORMAT;
    message.window_id = client->window_id;
    message.pixel_format = format;
    return transact(client, &message, -1);
}

int lh_client_move(LhClient *client, int32_t x, int32_t y)
{
    LhProtocolMessage message;

    if (!client || !client->window_id) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_MOVE;
    message.window_id = client->window_id;
    message.x = x;
    message.y = y;
    return transact(client, &message, -1);
}

int lh_client_clipboard_set(LhClient *client, const char *text,
                            size_t length)
{
    LhProtocolMessage message;

    if (!client || client->fd < 0 || (length && !text)) {
        errno = EINVAL;
        return -1;
    }
    if (length >= LH_PROTOCOL_CLIPBOARD_SIZE) {
        errno = E2BIG;
        return -1;
    }
    if (length && memchr(text, '\0', length) != NULL) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_CLIPBOARD_SET;
    message.window_id = client->window_id;
    message.clipboard_length = (uint32_t)length;
    if (length)
        memcpy(message.clipboard_text, text, length);
    message.clipboard_text[length] = '\0';
    return transact(client, &message, -1);
}

int lh_client_clipboard_get(LhClient *client, char *buffer,
                            size_t capacity, size_t *length)
{
    LhProtocolMessage message;
    size_t required;

    if (!client || client->fd < 0 || (!buffer && capacity)) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_CLIPBOARD_GET;
    message.window_id = client->window_id;
    if (transact(client, &message, -1) != 0)
        return -1;

    required = message.clipboard_length;
    if (required >= sizeof(message.clipboard_text) ||
        message.clipboard_text[required] != '\0' ||
        memchr(message.clipboard_text, '\0', required) != NULL) {
        if (client->fd >= 0)
            close(client->fd);
        client->fd = -1;
        errno = EPROTO;
        return -1;
    }
    if (length)
        *length = required;
    if (!buffer || capacity <= required) {
        if (buffer && capacity)
            buffer[0] = '\0';
        errno = ENOSPC;
        return -1;
    }
    memcpy(buffer, message.clipboard_text, required + 1);
    return 0;
}

int lh_client_poll_event(LhClient *client, LhProtocolEvent *event,
                         int timeout_ms)
{
    LhProtocolMessage message;
    int64_t deadline;
    int64_t now;

    if (!client || client->fd < 0 || !event || timeout_ms < -1) {
        errno = EINVAL;
        return -1;
    }
    if (client->event_count) {
        size_t capacity =
            sizeof(client->events) / sizeof(client->events[0]);
        *event = client->events[client->event_head];
        client->event_head = (client->event_head + 1) % capacity;
        --client->event_count;
        return 1;
    }

    deadline = -1;
    if (timeout_ms >= 0) {
        now = monotonic_ms();
        if (now < 0)
            return -1;
        deadline = now + timeout_ms;
    }
    if (receive_packet(client->fd, &message, deadline) != 0) {
        int saved = errno;
        if (saved == ETIMEDOUT)
            return 0;
        if (saved == EPROTO || saved == ECONNRESET) {
            close(client->fd);
            client->fd = -1;
        }
        errno = saved;
        return -1;
    }
    if (message.magic != LH_PROTOCOL_MAGIC ||
        message.version != LH_PROTOCOL_VERSION ||
        message.type != LH_PROTOCOL_EVENT ||
        message.window_id != client->window_id) {
        close(client->fd);
        client->fd = -1;
        errno = EPROTO;
        return -1;
    }
    event->kind = message.event_kind;
    event->code = message.event_code;
    event->value = message.event_value;
    event->time_us = message.event_time_us;
    event->pointer_x = message.pointer_x;
    event->pointer_y = message.pointer_y;
    event->x = message.x;
    event->y = message.y;
    event->width = message.width;
    event->height = message.height;
    return 1;
}

int lh_client_window_destroy(LhClient *client)
{
    LhProtocolMessage message;

    if (!client || !client->window_id) {
        errno = EINVAL;
        return -1;
    }
    if (client->fd >= 0) {
        memset(&message, 0, sizeof(message));
        message.magic = LH_PROTOCOL_MAGIC;
        message.version = LH_PROTOCOL_VERSION;
        message.type = LH_PROTOCOL_DESTROY;
        message.window_id = client->window_id;
        if (transact(client, &message, -1) != 0)
            return -1;
    }

    if (client->pixels && client->map_size)
        (void)munmap(client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    client->pixels = NULL;
    client->memfd = -1;
    client->map_size = 0;
    client->width = 0;
    client->height = 0;
    client->window_id = 0;
    return 0;
}

void lh_client_close(LhClient *client)
{
    if (!client)
        return;
    if (client->window_id && client->fd >= 0)
        (void)lh_client_window_destroy(client);
    client_release_local(client);
}

int lh_client_clipboard_offer_set(LhClient *client,
                                 const LhClipboardData *formats,
                                 size_t format_count)
{
    (void)client;
    (void)formats;
    (void)format_count;
    errno = ENOSYS;
    return -1;
}

int lh_client_clipboard_offer_get(LhClient *client,
                                 LhClipboardOffer *offer)
{
    (void)client;
    (void)offer;
    errno = ENOSYS;
    return -1;
}

int lh_client_clipboard_offer_read(const LhClipboardOffer *offer,
                                  const char *mime_type, void *buffer,
                                  size_t capacity, size_t *length)
{
    (void)offer;
    (void)mime_type;
    (void)buffer;
    (void)capacity;
    (void)length;
    errno = ENOSYS;
    return -1;
}

void lh_client_clipboard_offer_close(LhClipboardOffer *offer)
{
    if (offer)
        offer->fd = -1;
}
