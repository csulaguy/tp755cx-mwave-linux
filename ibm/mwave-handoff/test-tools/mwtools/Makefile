# Debian woody (gcc 2.95, glibc 2.2, kernel 2.4, i386). Run the tools as root.
CC = gcc
CFLAGS = -O2 -Wall

all: mwprobe mwmem

mwprobe: mwprobe.o mwbios.o
	$(CC) -o $@ mwprobe.o mwbios.o

mwmem: mwmem.o
	$(CC) -o $@ mwmem.o

mwprobe.o: mwprobe.c mwhw.h mwbios.h mwcfg.h
mwbios.o: mwbios.c mwbios.h
mwmem.o: mwmem.c mwhw.h

clean:
	rm -f *.o mwprobe mwmem
