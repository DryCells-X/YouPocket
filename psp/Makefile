TARGET = PSPTube
OBJS = main.o
CFLAGS = -O2 -G0 -Wall
BUILD_PRX = 1
PSP_FW_VERSION = 600
LIBS = -ljpeg -lpspaudio -lpsputility -lpspnet_inet -lpspnet_apctl -lpspnet
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = PSPTube
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
