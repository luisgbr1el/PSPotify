TARGET = PSPotify

CSPOT_DIR = third_party/cspot/cspot
BELL_DIR = $(CSPOT_DIR)/bell
GEN_DIR = third_party/cspot_gen

CSPOT_SRCS = $(wildcard $(CSPOT_DIR)/src/*.cpp)
PROTO_SRCS = $(wildcard $(GEN_DIR)/protobuf/*.pb.c)
NANOPB_SRCS = $(BELL_DIR)/external/nanopb/pb_common.c \
              $(BELL_DIR)/external/nanopb/pb_decode.c \
              $(BELL_DIR)/external/nanopb/pb_encode.c

BELL_UTIL_SRCS = $(wildcard $(BELL_DIR)/main/utilities/*.cpp) \
                 $(BELL_DIR)/main/utilities/aes.c

BELL_IO_SRCS = $(BELL_DIR)/main/io/BinaryReader.cpp \
               $(BELL_DIR)/main/io/BinaryStream.cpp \
               $(BELL_DIR)/main/io/BufferedStream.cpp \
               $(BELL_DIR)/main/io/CircularBuffer.cpp \
               $(BELL_DIR)/main/io/FileStream.cpp \
               $(BELL_DIR)/main/io/HTTPClient.cpp \
               $(BELL_DIR)/main/io/SocketStream.cpp \
               $(BELL_DIR)/main/io/TLSSocket.cpp \
               $(BELL_DIR)/main/io/URLParser.cpp \
               $(BELL_DIR)/main/io/X509Bundle.cpp \
               $(BELL_DIR)/main/io/picohttpparser.c

BELL_PLAT_SRCS = $(BELL_DIR)/main/platform/linux/WrappedSemaphore.cpp

APP_SRCS = src/main.c src/net.c src/ui.c src/storage.c src/image.c \
           src/i18n.c src/spotify_auth.c src/spotify_api.c src/cspot_player.cpp

ALL_SRCS = $(APP_SRCS) $(CSPOT_SRCS) $(PROTO_SRCS) $(NANOPB_SRCS) \
           $(BELL_UTIL_SRCS) $(BELL_IO_SRCS) $(BELL_PLAT_SRCS)

OBJS = $(patsubst %.c,%.o,$(patsubst %.cpp,%.o,$(ALL_SRCS)))

INCDIR = src \
         $(CSPOT_DIR)/include \
         $(GEN_DIR) \
         $(BELL_DIR)/external/nanopb \
         $(BELL_DIR)/external/nlohmann_json/include \
         $(BELL_DIR)/main/utilities/include \
         $(BELL_DIR)/main/io/include \
         $(BELL_DIR)/main/audio-sinks/include \
         $(BELL_DIR)/main/platform \
         $(PSPDEV)/psp/include/cjson \
         $(PSPDEV)/psp/include/tremor \
         $(PSPDEV)/psp/include

COMMON_DEFS = -DPB_ENABLE_MALLOC -DPB_FIELD_32BIT -DUSE_DEFAULT_STDLIB=1 -DTARGET_OS_IPHONE=0 \
              -DBELL_DISABLE_CODECS -DBELL_DISABLE_MQTT -DBELL_DISABLE_WEBSERVER \
              -DBELL_DISABLE_SINKS -DBELL_ONLY_CJSON -DBELL_VORBIS_FLOAT

CFLAGS = -O2 -G0 -Wall -std=gnu11 $(COMMON_DEFS)
CXXFLAGS = -O2 -G0 -Wall -std=gnu++20 -Wno-sign-compare -Wno-unused-variable $(COMMON_DEFS) -include src/psp_compat.h
ASFLAGS = $(CFLAGS)

LIBDIR = $(PSPDEV)/psp/lib
LIBS = -lstdc++ -lfmt -lvorbisfile -lvorbis -logg -lintrafont -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lcjson -lz \
       -lpspgu -lpspgum -lpspaudio -lpsppower -lpspwlan

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = PSPotify
PSP_EBOOT_ICON = assets/ICON0.PNG
PSP_EBOOT_PIC0 = assets/PIC0.PNG
PSP_EBOOT_PIC1 = assets/PIC1.PNG
PSP_FW_VERSION = 660
BUILD_PRX = 1
SFOFLAGS += -s APP_VER=1.0.0

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
