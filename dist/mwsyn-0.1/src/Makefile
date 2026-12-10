# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
# ThinkPad 755 (Debian woody, gcc 2.95, kernel 2.2.20)
CC = gcc
CFLAGS = -O2
KINC = /usr/src/kernel-headers-2.2.20/include
all: mwprobe mwplay mwpeek mwdmat mwsyn mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix mwmidid mwmemflush mwdma.o mwdsp.o mwmidi.o
mwprobe: mwprobe.c mwbios.c mwbios.h mwcfg.h mwhw.h
	$(CC) $(CFLAGS) -o $@ mwprobe.c mwbios.c
mwplay: mwplay.c mwhw.h
	$(CC) $(CFLAGS) -o $@ mwplay.c -lm
mwpeek: mwpeek.c mwhw.h
	$(CC) $(CFLAGS) -o $@ mwpeek.c
mwdmat: mwdmat.c
	$(CC) $(CFLAGS) -o $@ mwdmat.c -lm
mwsyn: mwsyn.c syneng.h mwcommon.h mwhw.h
	$(CC) $(CFLAGS) -o $@ mwsyn.c -lm
mwtrk: mwtrk.c syneng.h mwcommon.h mwhw.h
	$(CC) $(CFLAGS) -o $@ mwtrk.c -lm
mwtrk-oss: mwtrk.c mwcommon.h softsyn.h
	$(CC) $(CFLAGS) -DMWTRK_OSS -o $@ mwtrk.c -lm
mwtrk-seq: mwtrk.c mwcommon.h seqsyn.h
	$(CC) $(CFLAGS) -DMWTRK_SEQ -o $@ mwtrk.c -lm
mwplayoss: mwplayoss.c
	$(CC) $(CFLAGS) -o $@ mwplayoss.c -lm
mwmix: mwmix.c
	$(CC) $(CFLAGS) -o $@ mwmix.c

mwseqplay: mwseqplay.c mwcommon.h
	$(CC) $(CFLAGS) -o $@ mwseqplay.c -lm
mwmemflush: mwmemflush.c
	$(CC) $(CFLAGS) -o $@ mwmemflush.c
mwmidid: mwmidid.c syneng.h mwcommon.h mwhw.h
	$(CC) $(CFLAGS) -o $@ mwmidid.c -lm
mwmidi.o: mwmidi.c
	$(CC) -D__KERNEL__ -DMODULE -O2 -fomit-frame-pointer -Wall -I$(KINC) -c mwmidi.c -o mwmidi.o
mwdsp.o: mwdsp.c
	$(CC) -D__KERNEL__ -DMODULE -O2 -fomit-frame-pointer -Wall -I$(KINC) -c mwdsp.c -o mwdsp.o
mwdma.o: mwdma.c
	$(CC) -D__KERNEL__ -DMODULE -O2 -fomit-frame-pointer -I$(KINC) -c mwdma.c -o mwdma.o
clean:
	rm -f mwprobe mwplay mwpeek mwdmat mwsyn mwtrk mwtrk-oss mwtrk-seq mwplayoss mwseqplay mwmix mwmidid mwmemflush mwdma.o mwdsp.o mwmidi.o
