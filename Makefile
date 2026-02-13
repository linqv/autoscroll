CC ?= cc
PKG_CONFIG ?= pkg-config

BUILD_DIR := build
CORE_BIN := $(BUILD_DIR)/autoscroll
UI_BIN := $(BUILD_DIR)/autoscroll-ui

CORE_SRCS := \
	src/main.c \
	src/log.c \
	src/config.c \
	src/device.c \
	src/scroll.c \
	src/passthrough.c \
	src/evloop.c \
	src/ui.c

CORE_OBJS := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(CORE_SRCS))
UI_OBJ := $(BUILD_DIR)/ui-main.o

BASE_CFLAGS := -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -D_GNU_SOURCE
CPPFLAGS += -Isrc

AUTOSCROLL_BUILD_UI ?= 1
UI_PKGS := x11 xext xfixes

ifeq ($(AUTOSCROLL_BUILD_UI),0)
HAVE_UI := 0
else
HAVE_UI := $(shell $(PKG_CONFIG) --exists $(UI_PKGS) 2>/dev/null && echo 1 || echo 0)
endif

ifeq ($(HAVE_UI),1)
UI_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(UI_PKGS))
UI_LIBS := $(shell $(PKG_CONFIG) --libs $(UI_PKGS))
endif

ALL_BINS := $(CORE_BIN)
ifeq ($(HAVE_UI),1)
ALL_BINS += $(UI_BIN)
endif

.PHONY: all clean ui

all: $(ALL_BINS)
ifeq ($(AUTOSCROLL_BUILD_UI),0)
	@echo "UI build disabled (AUTOSCROLL_BUILD_UI=0)."
else ifeq ($(HAVE_UI),0)
	@echo "UI build skipped: missing x11/xext/xfixes development packages."
endif

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: src/%.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(BASE_CFLAGS) -c $< -o $@

$(CORE_BIN): $(CORE_OBJS)
	$(CC) $^ -lm -o $@

$(UI_OBJ): ui-client/main.c | $(BUILD_DIR)
	$(CC) $(BASE_CFLAGS) $(UI_CFLAGS) -c $< -o $@

$(UI_BIN): $(UI_OBJ)
	$(CC) $^ $(UI_LIBS) -o $@

ui: $(UI_BIN)

clean:
	rm -rf $(BUILD_DIR)
