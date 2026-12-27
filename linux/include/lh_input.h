#ifndef LH_INPUT_H
#define LH_INPUT_H

#include <stddef.h>
#include <stdint.h>
#include <linux/input.h>

typedef enum LhInputKind {
    LH_INPUT_KEY = 1,
    LH_INPUT_POINTER_REL = 2,
    LH_INPUT_POINTER_ABS = 3,
    LH_INPUT_POINTER_BUTTON = 4
} LhInputKind;

typedef struct LhInputEvent {
    LhInputKind kind;
    uint16_t code;
    int32_t value;
    int64_t time_us;
} LhInputEvent;

typedef struct LhInputDecoder {
    int dropped;
} LhInputDecoder;

typedef int (*LhInputEmit)(const LhInputEvent *event, void *context);

void lh_input_decoder_init(LhInputDecoder *decoder);
int lh_input_decode(LhInputDecoder *decoder,
                    const struct input_event *raw,
                    LhInputEmit emit,
                    void *context);
int lh_input_open_device(const char *path, char *name, size_t name_size);
int lh_input_self_test(void);

#endif
