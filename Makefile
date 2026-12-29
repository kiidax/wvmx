CFLAGS=-I./include
O=o
OBJS := \
	wvmx.$O io.$O pci.$O vga.$O ide.$O virtio.$O vesa.$O \
	nanosec.$O ksetup.$O

ifeq ($(OS),Windows_NT)
CC := x86_64-w64-mingw32-gcc
EXE=.exe
OBJS += exithwhp.$O p9posix.$O
LIBS = -lwinhvplatform -lwinhvemulation -lpthread
else
EXE=
OBJS += exithkvm.$O p9posix.$O
LIBS = -lpthread
endif

test: wvmx$(EXE)
	./wvmx$(EXE) -c stdio -d hda.img -D 9pc console=0

wvmx$(EXE): $(OBJS)
	$(CC) $(LDFLAGS) $^ -o $@ $(LIBS)

hda.img:
	dd if=/dev/zero of=hda.img count=200

ctags:
	ctags *.[ch]

%.$(O): %.c
	$(CC) -c -g $(CFLAGS) $^

%.$(O): dat.h fns.h

clean:
	rm -f wvmx$(EXE) $(OBJS)
