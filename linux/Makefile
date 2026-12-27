CC ?= cc
CPPFLAGS += -D_GNU_SOURCE -Iinclude
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror
LDLIBS += -ldrm

BUILD := build
TARGET := $(BUILD)/lh-linux-probe
SOURCES := src/main.c src/drm_probe.c
OBJECTS := $(SOURCES:src/%.c=$(BUILD)/%.o)

.PHONY: all clean check
all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS)

$(BUILD)/%.o: src/%.c
	@mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

check: $(TARGET)
	$(TARGET) --self-test

clean:
	rm -rf $(BUILD)
