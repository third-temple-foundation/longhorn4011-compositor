#include "lh_client.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void client_init(LhClient *client)
{
    memset(client, 0, sizeof(*client));
    client->fd = -1;
    client->memfd = -1;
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
        .pointer_y = message->pointer_y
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
    ssize_t sent, received;
    uint32_t expected_type;

    if (!client || !message || client->fd < 0) {
        errno = ENOTCONN;
        return -1;
    }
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
    sent = sendmsg(client->fd, &header, MSG_NOSIGNAL);
    if (sent != (ssize_t)sizeof(*message)) {
        if (sent >= 0)
            errno = EIO;
        return -1;
    }

    for (;;) {
        do {
            received = recv(client->fd, message, sizeof(*message), 0);
        } while (received < 0 && errno == EINTR);
        if (received != (ssize_t)sizeof(*message) ||
            message->magic != LH_PROTOCOL_MAGIC ||
            message->version != LH_PROTOCOL_VERSION) {
            errno = EPROTO;
            return -1;
        }
        if (message->type == LH_PROTOCOL_EVENT) {
            if (message->window_id != client->window_id) {
                errno = EPROTO;
                return -1;
            }
            if (queue_event(client, message) != 0)
                return -1;
            continue;
        }
        if (message->type != expected_type) {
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
    memfd = memfd_create("longhorn4011-surface", MFD_CLOEXEC | MFD_ALLOW_SEALING);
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
    if (transact(client, &message, memfd) != 0) {
        int saved = errno;
        munmap(mapping, (size_t)bytes);
        close(memfd);
        close(client->fd);
        client->fd = -1;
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

int lh_client_poll_event(LhClient *client, LhProtocolEvent *event,
                         int timeout_ms)
{
    struct pollfd descriptor;
    LhProtocolMessage message;
    ssize_t received;
    size_t capacity;

    if (!client || client->fd < 0 || !event || timeout_ms < -1) {
        errno = EINVAL;
        return -1;
    }
    capacity = sizeof(client->events) / sizeof(client->events[0]);
    if (client->event_count) {
        *event = client->events[client->event_head];
        client->event_head = (client->event_head + 1) % capacity;
        --client->event_count;
        return 1;
    }

    descriptor.fd = client->fd;
    descriptor.events = POLLIN;
    descriptor.revents = 0;
    do {
        received = poll(&descriptor, 1, timeout_ms);
    } while (received < 0 && errno == EINTR);
    if (received <= 0)
        return (int)received;
    if (descriptor.revents & (POLLERR | POLLNVAL) ||
        ((descriptor.revents & POLLHUP) &&
         !(descriptor.revents & POLLIN))) {
        errno = ECONNRESET;
        return -1;
    }
    if (!(descriptor.revents & POLLIN))
        return 0;

    do {
        received = recv(client->fd, &message, sizeof(message), 0);
    } while (received < 0 && errno == EINTR);
    if (received != (ssize_t)sizeof(message) ||
        message.magic != LH_PROTOCOL_MAGIC ||
        message.version != LH_PROTOCOL_VERSION ||
        message.type != LH_PROTOCOL_EVENT ||
        message.window_id != client->window_id) {
        errno = EPROTO;
        return -1;
    }
    event->kind = message.event_kind;
    event->code = message.event_code;
    event->value = message.event_value;
    event->time_us = message.event_time_us;
    event->pointer_x = message.pointer_x;
    event->pointer_y = message.pointer_y;
    return 1;
}

int lh_client_window_destroy(LhClient *client)
{
    LhProtocolMessage message;

    if (!client || client->fd < 0 || !client->window_id) {
        errno = EINVAL;
        return -1;
    }
    memset(&message, 0, sizeof(message));
    message.magic = LH_PROTOCOL_MAGIC;
    message.version = LH_PROTOCOL_VERSION;
    message.type = LH_PROTOCOL_DESTROY;
    message.window_id = client->window_id;
    if (transact(client, &message, -1) != 0)
        return -1;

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
    if (client->window_id)
        (void)lh_client_window_destroy(client);
    if (client->pixels && client->map_size)
        (void)munmap(client->pixels, client->map_size);
    if (client->memfd >= 0)
        close(client->memfd);
    if (client->fd >= 0)
        close(client->fd);
    client_init(client);
}
