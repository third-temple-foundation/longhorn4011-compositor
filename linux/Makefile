CC ?= cc
PKG_CONFIG ?= pkg-config
CPPFLAGS += -D_GNU_SOURCE -Iinclude $(shell $(PKG_CONFIG) --cflags libdrm 2>/dev/null)
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Wpedantic -Werror
LDLIBS += $(shell $(PKG_CONFIG) --libs libdrm 2>/dev/null)
ifeq ($(strip $(LDLIBS)),)
LDLIBS += -ldrm
endif

BUILD := build
TARGET := $(BUILD)/lh-linux
DEMO := $(BUILD)/lh-demo
SOURCES := src/main.c src/drm_probe.c src/input.c src/surface.c src/compositor.c src/protocol.c src/client.c src/protocol_test.c src/shell.c src/process.c
OBJECTS := $(SOURCES:src/%.c=$(BUILD)/%.o)
HEADERS := $(wildcard include/*.h)

.PHONY: all clean check
all: $(TARGET) $(DEMO)

$(TARGET): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS)

$(DEMO): $(BUILD)/demo.o $(BUILD)/client.o
	$(CC) $(LDFLAGS) -o $@ $^

$(BUILD)/%.o: src/%.c $(HEADERS)
	@mkdir -p $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

check: $(TARGET) $(DEMO)
	$(TARGET) --self-test

clean:
	rm -rf $(BUILD)
