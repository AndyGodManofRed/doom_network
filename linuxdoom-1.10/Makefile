################################################################
#
# $Id:$
#
# $Log:$
#
CC=  gcc  # gcc or g++

CFLAGS=-g -Wall -DNORMALUNIX -DLINUX # -DUSEASM 
LDFLAGS=-L/usr/X11R6/lib
LIBS=-lXext -lX11 -lnsl -lm
PTHREAD_FLAGS ?= -pthread

# Legacy DOOM needs GNU89 unless the caller selects a C standard.
ifeq ($(filter -std=%,$(CC) $(CFLAGS)),)
DEFAULT_CSTD = -std=gnu89
endif

# subdirectory for objects
O=linux

PROTO_TEST = $(O)/tests/a01_proto_contract_test
PROTO_FRAME_TEST = $(O)/tests/a02_proto_frame_test
PROTO_BODY_TEST = $(O)/tests/a02_proto_body_test
PROTO_SMOKES = $(addprefix $(O)/tests/,a02_proto_server_smoke a02_proto_loadgen_smoke a02_proto_client_smoke)
PROTO_TESTS = $(PROTO_TEST) $(PROTO_FRAME_TEST) $(PROTO_BODY_TEST) $(PROTO_SMOKES)
PROTO_TEST_VECTORS = tests/a01_proto_vectors.c
PROTO_TEST_HEADERS = n_types.h n_proto.h tests/a01_proto_vectors.h
PROTO_TEST_CFLAGS = -std=gnu11 -Wall -Wextra -Wpedantic -Werror
CHECK_PROTO_HEADER = $(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) -I. -x c -fsyntax-only -

COMMON_TESTS = $(addprefix $(O)/tests/,a03_time_test a03_hash_test a03_sendq_test)
COMMON_TEST_CFLAGS ?= -std=gnu11 -Wall -Wextra -Wpedantic -Werror
LOG_TEST = $(O)/tests/a03_log_test
MOCK_SERVER = $(O)/tests/dnet-mock-server
SERVER_CONFIG_TEST = $(O)/tests/b01_server_config_test
SERVER_STARTUP_TEST = $(O)/tests/b01_startup_faults
IPC_RECORD_TEST = $(O)/tests/b03_ipc_test
IPC_SOCKET_TEST = $(O)/tests/b03_ipc_socket_test
IPC_CHANNEL_TEST = $(O)/tests/b03_ipc_channel_test
WORKER_INGRESS_TEST = $(O)/tests/b02_worker_test
PYTHON ?= python3
MOCK_WAD ?= ../doom1.wad
DNET_OBJS = $(addprefix $(O)/common/,n_proto.o n_proto_body.o n_crc.o n_time.o n_hash.o n_socket.o \
                                    n_log.o n_log_json.o n_log_sink.o)
DNET_DEPS = $(DNET_OBJS:.o=.d)
DNET_LIB = $(O)/lib/libdnet.a
DNET_CFLAGS ?= -std=gnu11 -Wall -Wextra -Wpedantic
DNET_LIBS = -lcrypto $(PTHREAD_FLAGS)
SERVER_OBJS = $(addprefix $(O)/server/,i_svmain.o i_server.o i_server_startup.o)
SERVER_DEPS = $(SERVER_OBJS:.o=.d)
SERVER = $(O)/doom-server

# not too sophisticated dependency
OBJS=				\
		$(O)/doomdef.o		\
		$(O)/doomstat.o		\
		$(O)/dstrings.o		\
		$(O)/i_system.o		\
		$(O)/i_sound.o		\
		$(O)/i_video.o		\
		$(O)/i_net.o			\
		$(O)/tables.o			\
		$(O)/f_finale.o		\
		$(O)/f_wipe.o 		\
		$(O)/d_main.o			\
		$(O)/d_net.o			\
		$(O)/d_items.o		\
		$(O)/g_game.o			\
		$(O)/m_menu.o			\
		$(O)/m_misc.o			\
		$(O)/m_argv.o  		\
		$(O)/m_bbox.o			\
		$(O)/m_fixed.o		\
		$(O)/m_swap.o			\
		$(O)/m_cheat.o		\
		$(O)/m_random.o		\
		$(O)/am_map.o			\
		$(O)/p_ceilng.o		\
		$(O)/p_doors.o		\
		$(O)/p_enemy.o		\
		$(O)/p_floor.o		\
		$(O)/p_inter.o		\
		$(O)/p_lights.o		\
		$(O)/p_map.o			\
		$(O)/p_maputl.o		\
		$(O)/p_plats.o		\
		$(O)/p_pspr.o			\
		$(O)/p_setup.o		\
		$(O)/p_sight.o		\
		$(O)/p_spec.o			\
		$(O)/p_switch.o		\
		$(O)/p_mobj.o			\
		$(O)/p_telept.o		\
		$(O)/p_tick.o			\
		$(O)/p_saveg.o		\
		$(O)/p_user.o			\
		$(O)/r_bsp.o			\
		$(O)/r_data.o			\
		$(O)/r_draw.o			\
		$(O)/r_main.o			\
		$(O)/r_plane.o		\
		$(O)/r_segs.o			\
		$(O)/r_sky.o			\
		$(O)/r_things.o		\
		$(O)/w_wad.o			\
		$(O)/wi_stuff.o		\
		$(O)/v_video.o		\
		$(O)/st_lib.o			\
		$(O)/st_stuff.o		\
		$(O)/hu_stuff.o		\
		$(O)/hu_lib.o			\
		$(O)/s_sound.o		\
		$(O)/z_zone.o			\
		$(O)/info.o				\
		$(O)/sounds.o

CLIENT_OBJS = $(OBJS) $(O)/i_main.o
CLIENT_DEPS = $(CLIENT_OBJS:.o=.d)

all:	 $(O)/linuxxdoom

.PHONY: all clean lib server test-proto test-common test-logger test-mock-server test-server-config test-server-startup test-ipc-records test-ipc-sockets test-ipc-channel test-worker-ingress

clean:
	rm -f $(CLIENT_OBJS) $(CLIENT_DEPS) $(O)/linuxxdoom $(PROTO_TESTS) $(COMMON_TESTS) $(LOG_TEST) $(MOCK_SERVER)
	rm -f $(SERVER_CONFIG_TEST) $(SERVER_STARTUP_TEST) $(SERVER_OBJS) $(SERVER_DEPS) $(SERVER)
	rm -f $(IPC_RECORD_TEST) $(IPC_SOCKET_TEST) $(IPC_CHANNEL_TEST) $(WORKER_INGRESS_TEST)
	rm -f $(DNET_OBJS) $(DNET_DEPS) $(DNET_LIB) $(DNET_LIB).tmp

lib: $(DNET_LIB)

$(DNET_LIB): $(DNET_OBJS) Makefile | $(O)/lib
	rm -f $@.tmp
	$(AR) rcs $@.tmp $(DNET_OBJS)
	mv -f $@.tmp $@

$(DNET_OBJS): $(O)/common/%.o: %.c Makefile | $(O)/common
	$(CC) $(CPPFLAGS) $(DNET_CFLAGS) $(PTHREAD_FLAGS) -MMD -MP -c $< -o $@

test-proto: $(PROTO_TESTS)
	@set -e; for header in n_types.h n_proto.h; do \
		printf '#include "%s"\n' "$$header" | $(CHECK_PROTO_HEADER); \
		printf '#include <arpa/inet.h>\n#include "%s"\n' "$$header" | $(CHECK_PROTO_HEADER); \
		printf '#include "%s"\n#include <arpa/inet.h>\n' "$$header" | $(CHECK_PROTO_HEADER); \
	done
	@printf '%s\n' '#include "doomtype.h"' '#include <arpa/inet.h>' '#include "n_proto.h"' \
		| $(CHECK_PROTO_HEADER) -DLINUX
	@echo 'A01 public headers: 7 include checks passed'
	@set -e; for test in $(abspath $(PROTO_TESTS)); do "$$test"; done

$(PROTO_TEST): tests/a01_proto_contract_test.c $(PROTO_TEST_VECTORS) $(PROTO_TEST_HEADERS) Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) $(filter %.c,$^) -o $@

$(PROTO_FRAME_TEST) $(PROTO_BODY_TEST) $(PROTO_SMOKES): $(O)/tests/%: tests/%.c $(DNET_LIB) n_proto.h n_types.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) $(filter %.c,$^) $(DNET_LIB) $(DNET_LIBS) -o $@

$(PROTO_FRAME_TEST) $(PROTO_BODY_TEST): $(PROTO_TEST_VECTORS) tests/a01_proto_vectors.h
$(O)/tests/a02_proto_server_smoke: n_socket.h
$(O)/tests/a02_proto_loadgen_smoke: n_hash.h
$(O)/tests/a02_proto_client_smoke: doomtype.h n_time.h

test-common: $(COMMON_TESTS)
	@set -e; for test in $(abspath $(COMMON_TESTS)); do "$$test"; done

$(O)/tests/a03_time_test: tests/a03_time_test.c $(DNET_LIB) n_time.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $< $(DNET_LIB) $(DNET_LIBS) \
	    -Wl,--wrap=clock_gettime -o $@

$(O)/tests/a03_hash_test: tests/a03_hash_test.c $(DNET_LIB) n_hash.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $< $(DNET_LIB) $(DNET_LIBS) \
	    -Wl,--wrap=open,--wrap=read,--wrap=EVP_DigestInit_ex,--wrap=EVP_DigestUpdate,--wrap=EVP_DigestFinal_ex -o $@

$(O)/tests/a03_sendq_test: tests/a03_sendq_test.c $(DNET_LIB) n_socket.h n_proto.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $< $(DNET_LIB) $(DNET_LIBS) \
	    -Wl,--wrap=send,--wrap=malloc -o $@

test-logger: $(LOG_TEST)
	$(PYTHON) tests/a03_log_check.py "$(abspath $(LOG_TEST))"

$(LOG_TEST): tests/a03_log_test.c $(DNET_LIB) n_log.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $< $(DNET_LIB) $(DNET_LIBS) \
	    -Wl,--wrap=fwrite,--wrap=write -o $@

test-mock-server: $(MOCK_SERVER)
	$(PYTHON) tests/a07_mock_server_smoke.py "$(abspath $(MOCK_SERVER))" "$(MOCK_WAD)"

$(MOCK_SERVER): tests/dnet_mock_server.c $(DNET_LIB) n_proto.h n_types.h n_hash.h n_socket.h n_time.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) $< $(DNET_LIB) $(DNET_LIBS) -o $@

test-server-config: $(SERVER_CONFIG_TEST)
	"$(SERVER_CONFIG_TEST)"

$(SERVER_CONFIG_TEST): tests/b01_server_config_test.c i_server.c i_server.h n_log.h $(DNET_LIB) Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $(filter %.c,$^) $(DNET_LIB) $(DNET_LIBS) -o $@

server: $(SERVER)

$(SERVER): $(SERVER_OBJS) $(DNET_LIB)
	$(CC) $(DNET_CFLAGS) $(LDFLAGS) $(SERVER_OBJS) $(DNET_LIB) $(DNET_LIBS) -o $@

$(SERVER_OBJS): $(O)/server/%.o: %.c Makefile | $(O)/server
	$(CC) $(CPPFLAGS) $(DNET_CFLAGS) $(PTHREAD_FLAGS) -MMD -MP -c $< -o $@

test-server-startup: $(SERVER) $(SERVER_STARTUP_TEST)
	$(PYTHON) tests/b01_listener_probe.py
	$(PYTHON) tests/b01_startup_smoke.py "$(abspath $(SERVER))" "$(abspath $(SERVER_STARTUP_TEST))" "$(MOCK_WAD)"

$(SERVER_STARTUP_TEST): tests/b01_startup_faults.c $(SERVER_OBJS) $(DNET_LIB) | $(O)/tests
	$(CC) $(CPPFLAGS) $(DNET_CFLAGS) $< $(SERVER_OBJS) $(DNET_LIB) $(DNET_LIBS) \
	    -Wl,--wrap=socketpair,--wrap=fork,--wrap=epoll_create1,--wrap=send,--wrap=close -o $@

test-ipc-records: $(IPC_RECORD_TEST)
	@printf '%s\n' '#include "i_ipc.h"' | $(CHECK_PROTO_HEADER)
	@printf '%s\n' '#include "doomtype.h"' '#include "i_ipc.h"' | $(CHECK_PROTO_HEADER) -DLINUX
	"$(IPC_RECORD_TEST)"

test-ipc-sockets: $(IPC_SOCKET_TEST)
	"$(IPC_SOCKET_TEST)"

test-ipc-channel: $(IPC_CHANNEL_TEST)
	"$(IPC_CHANNEL_TEST)"

$(IPC_RECORD_TEST) $(IPC_SOCKET_TEST) $(IPC_CHANNEL_TEST): $(O)/tests/%: tests/%.c tests/b03_ipc_vectors.c tests/b03_ipc_vectors.h i_ipc.c i_ipc.h n_proto.h n_types.h n_proto_internal.h n_crc_internal.h $(DNET_LIB) Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG $(filter %.c,$^) $(DNET_LIB) $(DNET_LIBS) -o $@

test-worker-ingress: $(WORKER_INGRESS_TEST)
	"$(WORKER_INGRESS_TEST)"

# Test hooks in i_worker.c are compiled only into this test binary.
$(WORKER_INGRESS_TEST): tests/b02_worker_test.c tests/b03_ipc_vectors.c tests/b03_ipc_vectors.h i_worker.c i_worker.h i_ipc.c i_ipc.h n_proto.h n_types.h n_proto_internal.h n_crc_internal.h $(DNET_LIB) Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(COMMON_TEST_CFLAGS) -UNDEBUG -DI_WORKER_TESTING $(filter %.c,$^) $(DNET_LIB) $(DNET_LIBS) -o $@

$(O) $(O)/tests $(O)/common $(O)/lib $(O)/server:
	mkdir -p $@

$(O)/linuxxdoom:	$(CLIENT_OBJS) $(DNET_LIB)
	$(CC) $(CFLAGS) $(LDFLAGS) $(CLIENT_OBJS) \
	-o $(O)/linuxxdoom $(DNET_LIB) $(DNET_LIBS) $(LIBS)

# Rebuild existing objects once when this rule first adds dependency files.
$(O)/%.o:	%.c Makefile | $(O)
	$(CC) $(CFLAGS) $(DEFAULT_CSTD) $(PTHREAD_FLAGS) -MMD -MP -c $< -o $@

-include $(CLIENT_DEPS) $(DNET_DEPS) $(SERVER_DEPS)

#############################################################
#
#############################################################
