# libge: windows, from the user's session. (It's not a shared library: it's small)
C_CODE = ge.c events.c
CLEAN = libge.a

all: libge.a

LIB_NAME = libge

INSTALL_LIBS = libge.a

# (graphics/ge.h is in lib)
CFLAGS += $(LIBC_CFLAGS)

include $(BUILD_HELPERS)/Makefile.common
