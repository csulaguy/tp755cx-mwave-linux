/*
 * mwdmat - host side of the Mwave bus-master DMA tests (needs the mwdma
 * module loaded; reads /proc/mwdma for the buffer's physical address).
 *   mwdmat info              print phys address and size
 *   mwdmat fill HZ           fill the buffer with a 16-bit sine at 22050 Hz
 *   mwdmat pat               fill with a ramp: word i = i (to spot DMA'd data)
 *   mwdmat dump OFF N        dump N words at byte offset OFF
 *   mwdmat cascade           8237 channel 7: cascade mode, unmasked
 *   mwdmat mask              8237 channel 7: masked (DSP cannot get the bus)
 *   mwdmat stat              second 8237 status byte (0xD0): TC bits 0-3, DREQ 4-7
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/io.h>

static unsigned long phys, size;

static short *map(void)
{
	int fd = open("/dev/mem", O_RDWR);
	void *p;
	if (fd < 0) { perror("/dev/mem"); exit(1); }
	p = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, phys);
	if (p == MAP_FAILED) { perror("mmap"); exit(1); }
	return p;
}

int main(int argc, char **argv)
{
	FILE *f = fopen("/proc/mwdma", "r");
	unsigned long i;
	short *b;
	if (!f || fscanf(f, "%lx %lx", &phys, &size) != 2) { fprintf(stderr, "mwdma module not loaded\n"); return 1; }
	fclose(f);
	if (argc < 2 || !strcmp(argv[1], "info")) {
		printf("phys %08lx size %lx\n", phys, size);
		return 0;
	}
	if (!strcmp(argv[1], "stat")) {
		if (iopl(3)) { perror("iopl"); return 1; }
		printf("8237b status %02x\n", inb(0xd0));
		return 0;
	}
	if (!strcmp(argv[1], "cascade") || !strcmp(argv[1], "mask")) {
		if (iopl(3)) { perror("iopl"); return 1; }
		if (argv[1][0] == 'c') {
			outb(0x07, 0xd4);	/* mask ch7 while changing mode */
			outb(0xc3, 0xd6);	/* ch7 (3 on the second 8237): cascade */
			outb(0x03, 0xd4);	/* unmask ch7 */
			printf("ch7 cascade, unmasked\n");
		} else {
			outb(0x07, 0xd4);
			printf("ch7 masked\n");
		}
		return 0;
	}
	b = map();
	if (!strcmp(argv[1], "fill") && argc > 2) {
		double hz = atof(argv[2]);
		for (i = 0; i < size / 2; i++)
			b[i] = (short)(12000 * sin(2 * M_PI * hz * i / 22050.0));
		printf("sine %g Hz, %lu samples at %08lx\n", hz, size / 2, phys);
	} else if (!strcmp(argv[1], "pat")) {
		for (i = 0; i < size / 2; i++)
			b[i] = (short)i;
		printf("ramp, %lu words at %08lx\n", size / 2, phys);
	} else if (!strcmp(argv[1], "dump") && argc > 3) {
		unsigned long o = strtoul(argv[2], 0, 0) / 2, n = strtoul(argv[3], 0, 0);
		for (i = 0; i < n && o + i < size / 2; i++)
			printf("%s%04hx", i % 8 ? " " : (i ? "\n" : ""), b[o + i]);
		printf("\n");
	} else {
		fprintf(stderr, "bad command\n");
		return 1;
	}
	return 0;
}
