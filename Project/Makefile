# Build: make           -> ./server
#        make clean
#
# Bắt buộc -std=c11 vì bài được chấm bằng GCC 9.4 trên Ubuntu 20.04.
# -D_GNU_SOURCE: dưới -std=c11 glibc ẩn strdup, strcasestr...

CC      ?= gcc
CFLAGS  ?= -O2          # cờ tùy chọn, ví dụ: make CFLAGS="-O0 -g -fsanitize=address"
LDFLAGS ?=
BASE_CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -D_GNU_SOURCE -Isrc/common -Isrc/TCP_Server -MMD -MP
LDLIBS  = -lcrypto -lpthread

BUILD   = build

COMMON_SRC = src/common/cJSON.c src/common/protocol.c src/common/linebuf.c
SERVER_SRC = src/TCP_Server/main.c src/TCP_Server/config.c src/TCP_Server/cache.c src/TCP_Server/auth.c src/TCP_Server/storage.c \
             src/TCP_Server/pool.c src/TCP_Server/log.c src/TCP_Server/loop.c src/TCP_Server/request.c src/TCP_Server/dispatch.c \
             src/TCP_Server/session.c src/TCP_Server/team.c src/TCP_Server/challenge.c \
             src/TCP_Server/match.c src/TCP_Server/ship.c

COMMON_OBJ = $(COMMON_SRC:%.c=$(BUILD)/%.o)
SERVER_OBJ = $(SERVER_SRC:%.c=$(BUILD)/%.o)

.PHONY: all clean

all: server

server: $(SERVER_OBJ) $(COMMON_OBJ)
	$(CC) $(BASE_CFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(BASE_CFLAGS) $(CFLAGS) -c -o $@ $<

# cJSON là thư viện ngoài: không bật -Wpedantic cho nó.
$(BUILD)/src/common/cJSON.o: src/common/cJSON.c
	@mkdir -p $(dir $@)
	$(CC) -std=c11 $(CFLAGS) -Isrc/common -c -o $@ $<

clean:
	rm -rf $(BUILD) server

-include $(SERVER_OBJ:.o=.d) $(COMMON_OBJ:.o=.d)

.PHONY: client
client:
	@mkdir -p $(BUILD)/client
	cd $(BUILD)/client && qmake ../../src/TCP_Client/client.pro && $(MAKE)
