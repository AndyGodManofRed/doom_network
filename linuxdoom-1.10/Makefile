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
PROTO_CODEC_OBJS = $(addprefix $(O)/tests/,n_proto.o n_proto_body.o n_crc.o)
PROTO_TEST_VECTORS = tests/a01_proto_vectors.c
PROTO_TEST_HEADERS = n_types.h n_proto.h tests/a01_proto_vectors.h
PROTO_TEST_CFLAGS = -std=gnu11 -Wall -Wextra -Wpedantic -Werror
CHECK_PROTO_HEADER = $(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) -I. -x c -fsyntax-only -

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

.PHONY: all clean test-proto

clean:
	rm -f $(CLIENT_OBJS) $(CLIENT_DEPS) $(O)/linuxxdoom $(PROTO_TESTS) $(PROTO_CODEC_OBJS)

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

$(PROTO_CODEC_OBJS): $(O)/tests/%.o: %.c n_proto.h n_types.h Makefile | $(O)/tests
	$(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) -c $< -o $@

$(O)/tests/n_proto.o $(O)/tests/n_proto_body.o: n_proto_internal.h
$(O)/tests/n_proto.o $(O)/tests/n_crc.o: n_crc_internal.h

$(PROTO_FRAME_TEST) $(PROTO_BODY_TEST) $(PROTO_SMOKES): $(O)/tests/%: tests/%.c $(PROTO_CODEC_OBJS) n_proto.h n_types.h Makefile
	$(CC) $(CPPFLAGS) $(PROTO_TEST_CFLAGS) $(filter %.c %.o,$^) -o $@

$(PROTO_FRAME_TEST) $(PROTO_BODY_TEST): $(PROTO_TEST_VECTORS) tests/a01_proto_vectors.h
$(O)/tests/a02_proto_client_smoke: doomtype.h

$(O) $(O)/tests:
	mkdir -p $@

$(O)/linuxxdoom:	$(CLIENT_OBJS)
	$(CC) $(CFLAGS) $(PTHREAD_FLAGS) $(LDFLAGS) $(CLIENT_OBJS) \
	-o $(O)/linuxxdoom $(LIBS)

# Rebuild existing objects once when this rule first adds dependency files.
$(O)/%.o:	%.c Makefile | $(O)
	$(CC) $(CFLAGS) $(DEFAULT_CSTD) $(PTHREAD_FLAGS) -MMD -MP -c $< -o $@

-include $(CLIENT_DEPS)

#############################################################
#
#############################################################
