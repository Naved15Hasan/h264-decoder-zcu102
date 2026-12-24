CC ?= gcc
CFLAGS := -O2 -Wall -Wextra -Werror -pedantic -std=gnu11 -D_FILE_OFFSET_BITS=64 -Isrc -Ihal/include
all: native
native: h264_player_native zcu102_hdmi_bringup_native
h264_player_native: h264_player_hw.c hal/src/hal_hw.c hal/src/h264_dma.c hal/src/h264_diag.c
	$(CC) $(CFLAGS) $^ -o $@ -lm -lpthread -lrt
zcu102_hdmi_bringup_native: zcu102_hdmi_bringup.c
	$(CC) -O2 -Wall -Wextra -Werror -pedantic -std=c99 $^ -o $@
clean:
	rm -f h264_player_native zcu102_hdmi_bringup_native *.o
