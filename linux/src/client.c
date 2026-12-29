#include "lh_client.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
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

static int receive_packet_fd(int fd, LhProtocolMessage *message,
                             int64_t deadline, int *received_fd)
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
    int retained_fd = -1;
    int ready;

    if (received_fd)
        *received_fd = -1;
    ready = wait_fd(fd, POLLIN, deadline);
    if (ready <= 0) {
        if (ready == 0 && deadline >= 0)
            errno = ETIMEDOUT;
        return -1;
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
            if (received_fd && retained_fd < 0)
                retained_fd = fds[i];
            else
                close(fds[i]);
            ++fd_count;
        }
    }
    if (received != (ssize_t)sizeof(*message) ||
        (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
        fd_count > (received_fd ? 1u : 0u)) {
        if (retained_fd >= 0)
            close(retained_fd);
        fprintf(stderr,
                "CLIENT_PACKET_REJECT received=%zd expected=%zu flags=%d fd_count=%u has_fd_target=%d\n",
                received, sizeof(*message), header.msg_flags, fd_count,
                received_fd != NULL);
        errno = EPROTO;
        return -1;
    }
    if (received_fd)
        *received_fd = retained_fd;
    return 0;
}

static int receive_packet(int fd, LhProtocolMessage *message,
                          int64_t deadline)
{
    return receive_packet_fd(fd, message, deadline, NULL);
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

static int transact_with_fd(LhClient *client, LhProtocolMessage *message,
                             int send_fd, int *receive_fd)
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
        int packet_fd = -1;
        if (receive_packet_fd(client->fd, message, deadline,
                              &packet_fd) != 0) {
            int saved = errno;
            if (saved == ETIMEDOUT || saved == ECONNRESET ||
                saved == EPROTO) {
                close(client->fd);
                client->fd = -1;
            }
            fprintf(stderr,
                    "CLIENT_TRANSACT_REJECT stage=receive errno=%d type=%u window=%u\n",
                    saved, message->type, message->window_id);
            errno = saved;
            return -1;
        }
        if (message->magic != LH_PROTOCOL_MAGIC ||
            message->version != LH_PROTOCOL_VERSION) {
            fprintf(stderr,
                    "CLIENT_TRANSACT_REJECT stage=header magic=%08x version=%u expected_magic=%08x expected_version=%u\n",
                    message->magic, message->version,
                    LH_PROTOCOL_MAGIC, LH_PROTOCOL_VERSION);
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        if (message->type == LH_PROTOCOL_EVENT) {
            if (packet_fd >= 0) {
                fprintf(stderr,
                        "CLIENT_TRANSACT_REJECT stage=event-fd type=%u fd=%d\n",
                        message->event_kind, packet_fd);
                close(packet_fd);
                close(client->fd);
                client->fd = -1;
                errno = EPROTO;
                return -1;
            }
            if (message->window_id != client->window_id) {
                fprintf(stderr,
                        "CLIENT_TRANSACT_REJECT stage=event-window event=%u reply_window=%u client_window=%u\n",
                        message->event_kind, message->window_id,
                        client->window_id);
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
        if (message->type != expected_type ||
            (packet_fd >= 0 && expected_type != LH_PROTOCOL_CLIPBOARD_GET)) {
            fprintf(stderr,
                    "CLIENT_TRANSACT_REJECT stage=type expected=%u actual=%u status=%d window=%u client_window=%u packet_fd=%d\n",
                    expected_type, message->type, message->status,
                    message->window_id, client->window_id, packet_fd);
            if (packet_fd >= 0)
                close(packet_fd);
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        if (message->status < 0) {
            if (packet_fd >= 0)
                close(packet_fd);
            errno = -message->status;
            return -1;
        }
        if (expected_type == LH_PROTOCOL_CLIPBOARD_GET && packet_fd < 0) {
            fprintf(stderr,
                    "CLIENT_TRANSACT_REJECT stage=get-missing-fd status=%d window=%u\n",
                    message->status, message->window_id);
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        /*
         * CREATE assigns a new window ID and DESTROY clears the old ID.
         * Their acknowledgements are validated by the transition checks
         * below, not by the steady-state window identity check.
         */
        if (expected_type != LH_PROTOCOL_CREATE &&
            expected_type != LH_PROTOCOL_DESTROY &&
            message->window_id != client->window_id) {
            fprintf(stderr,
                    "CLIENT_TRANSACT_REJECT stage=steady-window expected_type=%u reply_window=%u client_window=%u\n",
                    expected_type, message->window_id, client->window_id);
            if (packet_fd >= 0)
                close(packet_fd);
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        if (receive_fd)
            *receive_fd = packet_fd;
        else if (packet_fd >= 0) {
            close(packet_fd);
            close(client->fd);
            client->fd = -1;
            errno = EPROTO;
            return -1;
        }
        break;
    }
    if ((expected_type == LH_PROTOCOL_CREATE && !message->window_id) ||
        (expected_type == LH_PROTOCOL_DESTROY && message->window_id != 0) ||
        (expected_type != LH_PROTOCOL_CREATE &&
         expected_type != LH_PROTOCOL_DESTROY &&
         message->window_id != client->window_id)) {
        fprintf(stderr,
                "CLIENT_TRANSACT_REJECT stage=transition expected_type=%u reply_window=%u client_window=%u\n",
                expected_type, message->window_id, client->window_id);
        errno = EPROTO;
        return -1;
    }
    return 0;
}

static int transact(LhClient *client, LhProtocolMessage *message,
                    int send_fd)
{
    return transact_with_fd(client, message, send_fd, NULL);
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


static int client_clipboard_mime_token(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '!' || c == '#' ||
           c == '$' || c == '%' || c == '&' || c == '*' ||
           c == '+' || c == '-' || c == '.' || c == '^' ||
           c == '_' || c == 39 || c == 96 || c == '|' || c == '~';
}

static int client_clipboard_mime_valid(const char *mime)
{
    size_t size, slash = SIZE_MAX, semicolon = SIZE_MAX;
    size_t i, parameter_start;

    if (!mime) {
        errno = EINVAL;
        return -1;
    }
    size = strnlen(mime, LH_CLIPBOARD_MIME_SIZE);
    if (size == LH_CLIPBOARD_MIME_SIZE) {
        errno = EINVAL;
        return -1;
    }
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
        if (i != slash && !client_clipboard_mime_token((unsigned char)mime[i])) {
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
            } else if (!client_clipboard_mime_token((unsigned char)mime[i])) {
                errno = EINVAL;
                return -1;
            }
        }
    }
    return 0;
}

static int clipboard_pwrite_all(int fd, const void *data,
                                size_t length, uint64_t offset)
{
    const unsigned char *bytes = data;
    size_t done = 0;
    while (done < length) {
        ssize_t n = pwrite(fd, bytes + done, length - done,
                           (off_t)(offset + done));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (n == 0) errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int clipboard_pread_all(int fd, void *data,
                               size_t length, uint64_t offset)
{
    unsigned char *bytes = data;
    size_t done = 0;
    while (done < length) {
        ssize_t n = pread(fd, bytes + done, length - done,
                          (off_t)(offset + done));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (n == 0) errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int client_clipboard_offer_validate(const LhClipboardOffer *offer)
{
    struct stat st;
    uint64_t expected = 0;
    size_t i, j;
    int seals;
    const int required = F_SEAL_SHRINK | F_SEAL_GROW |
                         F_SEAL_WRITE | F_SEAL_SEAL;

    if (!offer || offer->fd < 0 || offer->format_count == 0 ||
        offer->format_count > LH_CLIPBOARD_MAX_FORMATS ||
        offer->data_size > LH_PROTOCOL_CLIPBOARD_MAX_BYTES) {
        errno = EINVAL;
        return -1;
    }
    seals = fcntl(offer->fd, F_GET_SEALS);
    if (seals < 0)
        return -1;
    if ((seals & required) != required) {
        errno = EPERM;
        return -1;
    }
    if (fstat(offer->fd, &st) != 0)
        return -1;
    if (st.st_size < 0 || (uint64_t)st.st_size != offer->data_size) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < offer->format_count; ++i) {
        const LhClipboardFormat *format = &offer->formats[i];
        if (client_clipboard_mime_valid(format->mime_type) != 0)
            return -1;
        for (j = 0; j < i; ++j) {
            if (strcasecmp(format->mime_type,
                           offer->formats[j].mime_type) == 0) {
                errno = EEXIST;
                return -1;
            }
        }
        if (format->offset != expected ||
            format->offset > offer->data_size ||
            format->length > offer->data_size - format->offset) {
            errno = EINVAL;
            return -1;
        }
        expected += format->length;
    }
    if (expected != offer->data_size) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int lh_client_clipboard_offer_set(LhClient *client,
                                 const LhClipboardData *formats,
                                 size_t format_count)
{
    LhProtocolMessage message;
    uint64_t total = 0;
    size_t i, j;
    int fd, saved;

    if (!client || client->fd < 0 || !formats ||
        format_count == 0 || format_count > LH_CLIPBOARD_MAX_FORMATS) {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < format_count; ++i) {
        size_t mime_length;
        if (!formats[i].mime_type ||
            client_clipboard_mime_valid(formats[i].mime_type) != 0)
            return -1;
        mime_length = strlen(formats[i].mime_type);
        if (mime_length >= LH_CLIPBOARD_MIME_SIZE) {
            errno = ENAMETOOLONG;
            return -1;
        }
        if (formats[i].length && !formats[i].data) {
            errno = EINVAL;
            return -1;
        }
        for (j = 0; j < i; ++j) {
            if (strcasecmp(formats[i].mime_type,
                           formats[j].mime_type) == 0) {
                errno = EEXIST;
                return -1;
            }
        }
        if (formats[i].length > LH_PROTOCOL_CLIPBOARD_MAX_BYTES - total) {
            errno = E2BIG;
            return -1;
        }
        total += formats[i].length;
    }

    fd = memfd_create("lh-clipboard", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, (off_t)total) != 0)
        goto fail;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_CLIPBOARD_SET;
    message.window_id = client->window_id;
    message.clipboard_format_count = (uint32_t)format_count;
    message.clipboard_data_size = total;
    total = 0;
    for (i = 0; i < format_count; ++i) {
        LhProtocolClipboardFormat *target = &message.clipboard_formats[i];
        size_t mime_length = strlen(formats[i].mime_type);
        memcpy(target->mime, formats[i].mime_type, mime_length + 1);
        target->offset = total;
        target->length = formats[i].length;
        if (formats[i].length &&
            clipboard_pwrite_all(fd, formats[i].data,
                                 formats[i].length, total) != 0)
            goto fail;
        total += formats[i].length;
    }
    if (fcntl(fd, F_ADD_SEALS,
              F_SEAL_SHRINK | F_SEAL_GROW |
              F_SEAL_WRITE | F_SEAL_SEAL) != 0)
        goto fail;
    if (transact(client, &message, fd) != 0)
        goto fail;
    close(fd);
    return 0;

fail:
    saved = errno;
    close(fd);
    errno = saved;
    return -1;
}

int lh_client_clipboard_offer_get(LhClient *client,
                                 LhClipboardOffer *offer)
{
    LhProtocolMessage message;
    size_t i;
    int fd = -1;
    int saved;

    if (!client || client->fd < 0 || !offer) {
        errno = EINVAL;
        return -1;
    }
    memset(offer, 0, sizeof(*offer));
    offer->fd = -1;
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_CLIPBOARD_GET;
    message.window_id = client->window_id;
    if (transact_with_fd(client, &message, -1, &fd) != 0)
        return -1;
    offer->fd = fd;
    offer->data_size = message.clipboard_data_size;
    offer->format_count = message.clipboard_format_count;
    if (offer->format_count > LH_CLIPBOARD_MAX_FORMATS) {
        lh_client_clipboard_offer_close(offer);
        errno = EPROTO;
        return -1;
    }
    for (i = 0; i < offer->format_count; ++i) {
        memcpy(offer->formats[i].mime_type,
               message.clipboard_formats[i].mime,
               LH_CLIPBOARD_MIME_SIZE);
        offer->formats[i].offset = message.clipboard_formats[i].offset;
        offer->formats[i].length = message.clipboard_formats[i].length;
    }
    if (client_clipboard_offer_validate(offer) != 0) {
        saved = errno;
        lh_client_clipboard_offer_close(offer);
        errno = saved;
        return -1;
    }
    return 0;
}

int lh_client_clipboard_offer_read(const LhClipboardOffer *offer,
                                  const char *mime_type, void *buffer,
                                  size_t capacity, size_t *length)
{
    size_t i;
    if (!offer || offer->fd < 0 || !mime_type || !length) {
        errno = EINVAL;
        return -1;
    }
    if (client_clipboard_offer_validate(offer) != 0)
        return -1;
    for (i = 0; i < offer->format_count; ++i) {
        const LhClipboardFormat *format = &offer->formats[i];
        if (strcasecmp(format->mime_type, mime_type) != 0)
            continue;
        *length = (size_t)format->length;
        if (capacity < *length || (*length && !buffer)) {
            errno = capacity < *length ? ENOSPC : EINVAL;
            return -1;
        }
        if (*length &&
            clipboard_pread_all(offer->fd, buffer, *length,
                                format->offset) != 0)
            return -1;
        return 0;
    }
    errno = ENOENT;
    return -1;
}

void lh_client_clipboard_offer_close(LhClipboardOffer *offer)
{
    if (!offer)
        return;
    if (offer->fd >= 0)
        close(offer->fd);
    offer->fd = -1;
    offer->data_size = 0;
    offer->format_count = 0;
    memset(offer->formats, 0, sizeof(offer->formats));
}

int lh_client_clipboard_set(LhClient *client,
                            const char *text, size_t length)
{
    LhClipboardData format;
    if ((!text && length) || length >= LH_PROTOCOL_CLIPBOARD_SIZE ||
        (text && memchr(text, '\0', length) != NULL)) {
        errno = length >= LH_PROTOCOL_CLIPBOARD_SIZE ? E2BIG : EINVAL;
        return -1;
    }
    format.mime_type = "text/plain;charset=utf-8";
    format.data = text;
    format.length = length;
    return lh_client_clipboard_offer_set(client, &format, 1);
}

int lh_client_clipboard_get(LhClient *client, char *buffer,
                            size_t capacity, size_t *length)
{
    LhClipboardOffer offer;
    size_t needed = 0;
    int saved;

    if (!length || (capacity && !buffer)) {
        errno = EINVAL;
        return -1;
    }
    *length = 0;
    if (buffer && capacity)
        buffer[0] = '\0';
    memset(&offer, 0, sizeof(offer));
    offer.fd = -1;
    if (lh_client_clipboard_offer_get(client, &offer) != 0) {
        saved = errno;
        if (saved == ENODATA) {
            *length = 0;
            if (capacity == 0) {
                errno = ENOSPC;
                return -1;
            }
            if (buffer)
                buffer[0] = '\0';
            return 0;
        }
        errno = saved;
        return -1;
    }
    if (lh_client_clipboard_offer_read(
            &offer, "text/plain;charset=utf-8",
            NULL, 0, &needed) != 0 && errno != ENOSPC) {
        saved = errno;
        lh_client_clipboard_offer_close(&offer);
        errno = saved;
        return -1;
    }
    *length = needed;
    if (capacity <= needed || (!buffer && needed)) {
        lh_client_clipboard_offer_close(&offer);
        errno = ENOSPC;
        return -1;
    }
    if (needed &&
        lh_client_clipboard_offer_read(
            &offer, "text/plain;charset=utf-8",
            buffer, capacity - 1, &needed) != 0) {
        saved = errno;
        lh_client_clipboard_offer_close(&offer);
        errno = saved;
        return -1;
    }
    if (buffer)
        buffer[needed] = '\0';
    *length = needed;
    lh_client_clipboard_offer_close(&offer);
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

