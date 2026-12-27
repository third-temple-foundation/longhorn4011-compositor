#include "lh_input.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

void lh_input_decoder_init(LhInputDecoder *decoder)
{
    if (decoder)
        decoder->dropped = 0;
}

int lh_input_decode(LhInputDecoder *decoder,
                    const struct input_event *raw,
                    LhInputEmit emit,
                    void *context)
{
    LhInputEvent event;

    if (!decoder || !raw || !emit)
        return -1;

    if (raw->type == EV_SYN && raw->code == SYN_DROPPED) {
        decoder->dropped = 1;
        return 0;
    }
    if (decoder->dropped) {
        if (raw->type == EV_SYN && raw->code == SYN_REPORT)
            decoder->dropped = 0;
        return 0;
    }
    if (raw->type == EV_SYN)
        return 0;

    switch (raw->type) {
    case EV_KEY:
        event.kind = raw->code >= BTN_MISC
            ? LH_INPUT_POINTER_BUTTON : LH_INPUT_KEY;
        break;
    case EV_REL:
        event.kind = LH_INPUT_POINTER_REL;
        break;
    case EV_ABS:
        event.kind = LH_INPUT_POINTER_ABS;
        break;
    default:
        return 0;
    }

    event.code = raw->code;
    event.value = raw->value;
    event.time_us = (int64_t)raw->time.tv_sec * INT64_C(1000000)
                  + (int64_t)raw->time.tv_usec;
    return emit(&event, context);
}

int lh_input_open_device(const char *path, char *name, size_t name_size)
{
    int fd;
    unsigned long event_bits[(EV_MAX + sizeof(unsigned long) * 8) /
                             (sizeof(unsigned long) * 8)];

    if (!path || path[0] == '\0') {
        errno = EINVAL;
        return -1;
    }

    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;

    memset(event_bits, 0, sizeof(event_bits));
    if (ioctl(fd, EVIOCGBIT(0, sizeof(event_bits)), event_bits) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    if (name && name_size > 0) {
        if (ioctl(fd, EVIOCGNAME(name_size), name) < 0)
            (void)snprintf(name, name_size, "%s", "unknown evdev device");
        name[name_size - 1] = '\0';
    }

    return fd;
}

typedef struct LhInputTestState {
    unsigned int count;
    LhInputEvent last;
} LhInputTestState;

static int test_emit(const LhInputEvent *event, void *context)
{
    LhInputTestState *state = context;
    state->count++;
    state->last = *event;
    return 0;
}

int lh_input_self_test(void)
{
    LhInputDecoder decoder;
    LhInputTestState state = {0};
    struct input_event raw;

    lh_input_decoder_init(&decoder);
    memset(&raw, 0, sizeof(raw));
    raw.type = EV_KEY;
    raw.code = KEY_A;
    raw.value = 1;
    raw.time.tv_sec = 2;
    raw.time.tv_usec = 30;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0 ||
        state.count != 1 || state.last.kind != LH_INPUT_KEY ||
        state.last.code != KEY_A || state.last.time_us != 2000030)
        return 1;

    raw.type = EV_SYN;
    raw.code = SYN_DROPPED;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0)
        return 1;
    raw.type = EV_REL;
    raw.code = REL_X;
    raw.value = 12;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0 ||
        state.count != 1)
        return 1;
    raw.type = EV_SYN;
    raw.code = SYN_REPORT;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0 ||
        decoder.dropped != 0)
        return 1;
    raw.type = EV_REL;
    raw.code = REL_X;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0 ||
        state.count != 2 || state.last.kind != LH_INPUT_POINTER_REL)
        return 1;

    raw.type = EV_KEY;
    raw.code = BTN_LEFT;
    raw.value = 1;
    if (lh_input_decode(&decoder, &raw, test_emit, &state) != 0 ||
        state.count != 3 || state.last.kind != LH_INPUT_POINTER_BUTTON)
        return 1;

    return 0;
}
