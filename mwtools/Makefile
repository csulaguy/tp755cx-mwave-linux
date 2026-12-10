# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# Debian woody (gcc 2.95, glibc 2.2, kernel 2.4, i386). Run the tools as root.
CC = gcc
CFLAGS = -O2 -Wall

all: mwprobe mwmem mwload mwplay mwpeek aicplay mwfm mwcap mwwt mwsyn mwtrk mwdmat

mwprobe: mwprobe.o mwbios.o
	$(CC) -o $@ mwprobe.o mwbios.o

mwmem: mwmem.o
	$(CC) -o $@ mwmem.o

mwload: mwload.o
	$(CC) -o $@ mwload.o

mwpeek: mwpeek.o
	$(CC) -o $@ mwpeek.o

mwplay: mwplay.o
	$(CC) -o $@ mwplay.o -lm

mwcap: mwcap.o
	$(CC) -o $@ mwcap.o

mwfm: mwfm.o
	$(CC) -o $@ mwfm.o

mwtrk: mwtrk.o
	$(CC) -o $@ mwtrk.o -lm

mwsyn: mwsyn.o
	$(CC) -o $@ mwsyn.o -lm

mwdmat: mwdmat.o
	$(CC) -o $@ mwdmat.o -lm

mwwt: mwwt.o
	$(CC) -o $@ mwwt.o -lm

aicplay: aicplay.o
	$(CC) -o $@ aicplay.o -lm

mwprobe.o: mwprobe.c mwhw.h mwbios.h mwcfg.h
mwbios.o: mwbios.c mwbios.h
mwmem.o: mwmem.c mwhw.h
mwload.o: mwload.c mwhw.h
mwplay.o: mwplay.c mwhw.h
mwpeek.o: mwpeek.c mwhw.h
aicplay.o: aicplay.c mwhw.h
mwfm.o: mwfm.c mwhw.h
mwcap.o: mwcap.c mwhw.h
mwwt.o: mwwt.c

clean:
	rm -f *.o mwprobe mwmem mwload mwplay mwpeek aicplay mwfm mwcap mwwt
mwsyn.o: mwsyn.c mwhw.h
