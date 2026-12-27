#ifndef LH_INPUT_H
#define LH_INPUT_H
#include <stddef.h>
#include <stdint.h>
#include <linux/input.h>
#define LH_INPUT_MAX_DEVICES 32
#define LH_INPUT_PATH_SIZE 256
#define LH_INPUT_NAME_SIZE 128
typedef enum LhInputKind {
 LH_INPUT_KEY=1, LH_INPUT_POINTER_REL=2, LH_INPUT_POINTER_ABS=3,
 LH_INPUT_POINTER_BUTTON=4, LH_INPUT_SYN_DROPPED=5
} LhInputKind;
typedef struct LhInputEvent { LhInputKind kind; uint16_t code; int32_t value; int64_t time_us; } LhInputEvent;
typedef struct LhInputDecoder {
 int dropped;
 int sync_needed;
 uint8_t key_state[(KEY_MAX + 8) / 8];
} LhInputDecoder;
typedef struct LhInputDevice {
 int fd; unsigned int keyboard, pointer;
 char path[LH_INPUT_PATH_SIZE], name[LH_INPUT_NAME_SIZE];
 LhInputDecoder decoder;
 unsigned char pending[sizeof(struct input_event)];
 size_t pending_size;
 int32_t abs_min_x, abs_max_x, abs_min_y, abs_max_y;
 uint32_t output_width, output_height;
 unsigned int absolute_pointer;
} LhInputDevice;
typedef int (*LhInputEmit)(const LhInputEvent *, void *);
void lh_input_decoder_init(LhInputDecoder *);
int lh_input_decode(LhInputDecoder *, const struct input_event *, LhInputEmit, void *);
int lh_input_open_device(const char *, char *, size_t);
int lh_input_discover(LhInputDevice *, size_t);
void lh_input_devices_close(LhInputDevice *, size_t);
int lh_input_feed(LhInputDevice *, const void *, size_t, LhInputEmit, void *);
int lh_input_poll(LhInputDevice *, size_t, int, LhInputEmit, void *);
int lh_input_configure_pointer_bounds(LhInputDevice *, size_t,
                                      uint32_t width, uint32_t height);
uint32_t lh_input_key_to_unicode(uint16_t code, int shift, int caps_lock);
int lh_input_key_is_down(const LhInputDevice *, size_t, uint16_t code);
int lh_input_caps_lock_is_on(const LhInputDevice *, size_t);
int lh_input_self_test(void);
#endif
