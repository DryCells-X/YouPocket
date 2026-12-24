TARGET = YouPocket
OBJS = main.o
CFLAGS = -O2 -G0 -Wall
BUILD_PRX = 1
PSP_FW_VERSION = 600
LIBS = -ljpeg -lpspaudio -lpsputility -lpspnet_inet -lpspnet_apctl -lpspnet
EXTRA_TARGETS = EBOOT.PBP
PSPSDK = $(shell psp-config --pspsdk-path)
PSP_EBOOT_TITLE = YouPocket
PSP_EBOOT_ICON = ICON0.PNG
PSP_EBOOT_PIC1 = PIC1.PNG
LDFLAGS = -Wl,-u,sceUtilityGetSystemParamInt -Wl,-u,sceNetInetGetErrno
include $(PSPSDK)/lib/build.mak
