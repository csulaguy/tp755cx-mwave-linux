/* mwtrk - tracker-style MIDI player and mixer for the Mwave DSP wavetable
 * synth (IBM SYN22K) on the ThinkPad 755. Text UI, no library dependencies.
 *
 *   mwtrk [-x] [-n VOICES] [-m cp437|dec|utf8] [--nodsp] [FILE.MID | DIR]
 *
 * Brings the DSP up through mwsynctl (load, DMA cascade) and takes it down
 * again on exit in the safe order. --nodsp runs the UI without hardware.
 */
#include <signal.h>
#include <termios.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "syneng.h"

#define VERSION "0.1"
#define SYNCTL "/opt/mwave/syn/mwsynctl"
#define W 80
#define H 25

/* ---------------- screen ---------------- */
enum { G_H = 0x80, G_V, G_TL, G_TR, G_BL, G_BR, G_LT, G_RT, G_TT, G_BT, G_X,
       G_FULL, G_LOW, G_LIGHT, G_MED, G_DOT, G_PLAY, G_NOTE, G_LAST };
static const unsigned char cp437[] = { 0xc4, 0xb3, 0xda, 0xbf, 0xc0, 0xd9, 0xc3, 0xb4, 0xc2, 0xc1, 0xc5,
				       0xdb, 0xdc, 0xb0, 0xb1, 0xfa, 0x10, 0x0e };
static const char *utf8g[] = { "\xe2\x94\x80", "\xe2\x94\x82", "\xe2\x94\x8c", "\xe2\x94\x90", "\xe2\x94\x94", "\xe2\x94\x98",
			       "\xe2\x94\x9c", "\xe2\x94\xa4", "\xe2\x94\xac", "\xe2\x94\xb4", "\xe2\x94\xbc",
			       "\xe2\x96\x88", "\xe2\x96\x84", "\xe2\x96\x91", "\xe2\x96\x92", "\xc2\xb7", "\xe2\x96\xba", "\xe2\x99\xab" };
static const char decg[] = "qxlkmjtuwvnaaaa~`~";	/* DEC special graphics; blocks -> checkerboard */
enum { M_CP437, M_DEC, M_UTF8 };
static int mode;
static const char *mode_name[] = { "CP437", "DEC", "UTF-8" };

struct cell { unsigned char c, a; };
static struct cell scr[H][W], old[H][W];
static int force;
static char out[65536];
static int outn;
static int cx, cy;		/* drawing cursor */
static unsigned char cattr = 0x07;

/* attr = bg << 4 | fg (fg 0-15, bg 0-7) */
#define A(fg, bg) ((unsigned char)(((bg) << 4) | (fg)))
enum { BLACK, BLUE, GREEN, CYAN, RED, MAGENTA, BROWN, LGRAY, DGRAY, LBLUE, LGREEN, LCYAN, LRED, LMAGENTA, YELLOW, WHITE };

static void put(int x, int y, int c, unsigned char a)
{
	if (x < 0 || y < 0 || x >= W || y >= H) return;
	scr[y][x].c = (unsigned char)c; scr[y][x].a = a;
}
static void at(int x, int y, unsigned char a) { cx = x; cy = y; cattr = a; }
static void s_(const char *s) { while (*s) put(cx++, cy, (unsigned char)*s++, cattr); }
static void pr(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void pr(const char *fmt, ...)
{
	char b[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	s_(b);
}
static void fill(int x, int y, int w, int h, int c, unsigned char a)
{
	int i, j;
	for (j = y; j < y + h; j++) for (i = x; i < x + w; i++) put(i, j, c, a);
}
static void hline(int x, int y, int w, unsigned char a) { int i; for (i = 0; i < w; i++) put(x + i, y, G_H, a); }
static void box(int x, int y, int w, int h, unsigned char a, const char *title)
{
	int j;
	fill(x + 1, y + 1, w - 2, h - 2, ' ', a);
	put(x, y, G_TL, a); put(x + w - 1, y, G_TR, a); put(x, y + h - 1, G_BL, a); put(x + w - 1, y + h - 1, G_BR, a);
	hline(x + 1, y, w - 2, a); hline(x + 1, y + h - 1, w - 2, a);
	for (j = y + 1; j < y + h - 1; j++) { put(x, j, G_V, a); put(x + w - 1, j, G_V, a); }
	if (title) { at(x + (w - (int)strlen(title)) / 2 - 1, y, a); pr(" %s ", title); }
	/* shadow */
	for (j = y + 1; j <= y + h; j++) if (j < H && x + w < W) scr[j][x + w].a = A(DGRAY, BLACK);
	for (j = x + 1; j <= x + w && j < W; j++) if (y + h < H) scr[y + h][j].a = A(DGRAY, BLACK);
}

static void emit(const char *s) { int n = strlen(s); if (outn + n < (int)sizeof out) { memcpy(out + outn, s, n); outn += n; } }
static void emitc(int c) { if (outn < (int)sizeof out) out[outn++] = (char)c; }
static void flushout(void) { int o = 0; while (o < outn) { int r = write(1, out + o, outn - o); if (r <= 0) { if (errno == EINTR) continue; break; } o += r; } outn = 0; }

static void present(void)
{
	static const int ansi[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
	int x, y, la = -1, lx = -1, ly = -1, dec = 0;
	char b[32];
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			struct cell c = scr[y][x];
			if (!force && c.c == old[y][x].c && c.a == old[y][x].a) continue;
			if (y == H - 1 && x == W - 1) continue;	/* never write the last cell (scrolls) */
			if (x != lx || y != ly) { sprintf(b, "\033[%d;%dH", y + 1, x + 1); emit(b); }
			if (c.a != la) {
				sprintf(b, "\033[0;%s3%d;4%dm", (c.a & 8) ? "1;" : "", ansi[c.a & 7], ansi[(c.a >> 4) & 7]);
				emit(b); la = c.a;
			}
			if (c.c >= G_H && c.c < G_LAST) {
				int g = c.c - G_H;
				if (mode == M_CP437) emitc(cp437[g]);
				else if (mode == M_UTF8) emit(utf8g[g]);
				else { if (!dec) { emit("\033(0"); dec = 1; } emitc(decg[g]); }
			} else {
				if (dec) { emit("\033(B"); dec = 0; }
				emitc(c.c < 32 || c.c > 126 ? ' ' : c.c);
			}
			old[y][x] = c;
			lx = x + 1; ly = y;
		}
	if (dec) emit("\033(B");
	force = 0;
	flushout();
}

/* ---------------- terminal & keys ---------------- */
static struct termios tsave;
static int tty_raw;
enum { K_NONE = 0, K_UP = 1000, K_DOWN, K_LEFT, K_RIGHT, K_PGUP, K_PGDN, K_HOME, K_END, K_INS, K_DEL,
       K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_ESC, K_ENTER, K_BS };

static void term_on(void)
{
	struct termios t;
	tcgetattr(0, &tsave);
	t = tsave;
	t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
	t.c_iflag &= ~(IXON | ICRNL | INLCR | ISTRIP);
	t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSANOW, &t);
	tty_raw = 1;
	emit("\033[?25l\033[0m\033[2J");
	if (mode == M_CP437) emit("\033(U");
	flushout();
	force = 1;
}

static void term_off(void)
{
	if (!tty_raw) return;
	emit("\033(B\033[0m\033[2J\033[H\033[?25h");
	flushout();
	tcsetattr(0, TCSANOW, &tsave);
	tty_raw = 0;
}

static int rdbyte(int ms)
{
	fd_set f;
	struct timeval tv;
	unsigned char c;
	FD_ZERO(&f); FD_SET(0, &f);
	tv.tv_sec = ms / 1000; tv.tv_usec = (ms % 1000) * 1000;
	if (select(1, &f, 0, 0, &tv) <= 0) return -1;
	if (read(0, &c, 1) != 1) return -1;
	return c;
}

static int getkey(int ms)
{
	int c = rdbyte(ms), d, e, n;
	if (c < 0) return K_NONE;
	if (c == 13 || c == 10) return K_ENTER;
	if (c == 127 || c == 8) return K_BS;
	if (c != 27) return c;
	d = rdbyte(40);
	if (d < 0) return K_ESC;
	if (d == 'O') {
		e = rdbyte(40);
		switch (e) { case 'P': return K_F1; case 'Q': return K_F2; case 'R': return K_F3; case 'S': return K_F4;
			     case 'A': return K_UP; case 'B': return K_DOWN; case 'C': return K_RIGHT; case 'D': return K_LEFT;
			     case 'H': return K_HOME; case 'F': return K_END; }
		return K_NONE;
	}
	if (d != '[') return K_ESC;
	e = rdbyte(40);
	switch (e) {
	case 'A': return K_UP; case 'B': return K_DOWN; case 'C': return K_RIGHT; case 'D': return K_LEFT;
	case 'H': return K_HOME; case 'F': return K_END;
	case '[': e = rdbyte(40); return e >= 'A' && e <= 'E' ? K_F1 + (e - 'A') : K_NONE;	/* linux console F1-F5 */
	}
	if (e < '0' || e > '9') return K_NONE;
	n = e - '0';
	while ((e = rdbyte(40)) >= '0' && e <= '9') n = n * 10 + e - '0';
	if (e != '~') { while (e >= 0 && !(e >= '@' && e <= '~')) e = rdbyte(40); return K_NONE; }
	switch (n) {
	case 1: case 7: return K_HOME; case 4: case 8: return K_END; case 2: return K_INS; case 3: return K_DEL;
	case 5: return K_PGUP; case 6: return K_PGDN;
	case 11: return K_F1; case 12: return K_F2; case 13: return K_F3; case 14: return K_F4; case 15: return K_F5;
	case 17: return K_F6; case 18: return K_F7; case 19: return K_F8; case 20: return K_F9; case 21: return K_F10;
	}
	return K_NONE;
}

/* ---------------- song, pattern, transport ---------------- */
static struct song song;
static int have_song;
static char songpath[512];
static unsigned char *pat_note, *pat_vel;	/* rows x 16: note+1, velocity */
static long nrows;
static int rowticks = 1;
static long pos;			/* next event index */
static double songt;			/* current song time (s) */
static double basewall, basesong;
static int playing, paused, looping;
static int speed = 100;			/* tempo % */
static int sel;				/* selected channel */
static int solo = -1;
static int vu[16];
static int saved_mute[16];
static char msg[128];
static double msgt;
static int quit;
static int dsp_up;
static int exit_at_end;		/* -x: quit when the song ends */

static void status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void status(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	msgt = now();
}

static double tempo_at(double t)	/* BPM at song time t */
{
	long i;
	unsigned long us = 500000;
	for (i = 0; i < song.nev && song.ev[i].t <= t; i++) ;
	/* tempo events are kept with st=0xff, a=0x51 but without the value: derive from tick/time slope */
	if (!have_song || song.nev < 2) return 120;
	{
		long j = i > 0 ? i - 1 : 0, k = j;
		while (k + 1 < song.nev && song.ev[k + 1].tick == song.ev[j].tick) k++;
		if (k + 1 < song.nev && song.ev[k + 1].t > song.ev[j].t)
			us = (unsigned long)((song.ev[k + 1].t - song.ev[j].t) * 1e6 * song.div / (song.ev[k + 1].tick - song.ev[j].tick));
	}
	return us ? 60e6 / us : 120;
}

static void build_pattern(void)
{
	long i;
	free(pat_note); free(pat_vel);
	rowticks = song.div / 4 > 0 ? song.div / 4 : 1;
	nrows = song.lasttick / rowticks + 1;
	pat_note = calloc(nrows * 16, 1);
	pat_vel = calloc(nrows * 16, 1);
	for (i = 0; i < song.nev; i++) {
		struct mev *e = &song.ev[i];
		if ((e->st & 0xf0) == 0x90 && e->b) {
			long r = e->tick / rowticks;
			int c = e->st & 15;
			if (!pat_note[r * 16 + c] || e->b > pat_vel[r * 16 + c]) {
				pat_note[r * 16 + c] = (unsigned char)(e->a + 1);
				pat_vel[r * 16 + c] = e->b;
			}
		}
	}
}

static long cur_row(void)
{
	long i, lo = 0, hi = song.nev;
	/* tick at songt: interpolate between surrounding events */
	if (!have_song || !song.nev) return 0;
	while (lo < hi) { i = (lo + hi) / 2; if (song.ev[i].t <= songt) lo = i + 1; else hi = i; }
	if (lo == 0) return 0;
	if (lo >= song.nev) return nrows - 1;
	{
		struct mev *a = &song.ev[lo - 1], *b = &song.ev[lo];
		double f = b->t > a->t ? (songt - a->t) / (b->t - a->t) : 0;
		return (long)((a->tick + f * (b->tick - a->tick)) / rowticks);
	}
}

static void apply_mute(void)
{
	int c;
	for (c = 0; c < 16; c++) {
		int m = saved_mute[c] || (solo >= 0 && solo != c);
		if (m && !chmute[c]) { chmute[c] = 1; syn_release_chan(c); }
		else chmute[c] = m;
	}
	syn_flush();
}

static void seek_to(double t)
{
	long i;
	syn_release_chan(-1);
	syn_flush();
	syn_reset_chans();
	if (t < 0) t = 0;
	if (t > song.len) t = song.len;
	for (i = 0; i < song.nev && song.ev[i].t < t; i++)
		if ((song.ev[i].st & 0xf0) == 0xb0) syn_control(song.ev[i].st & 15, song.ev[i].a, song.ev[i].b);
	pos = i;
	songt = t;
	basesong = t; basewall = now();
}

static void transport_stop(void)
{
	playing = paused = 0;
	syn_all_off();
	seek_to(0);
}

static void transport_play(void)
{
	if (!have_song) { status("No song loaded: F2 opens a file"); return; }
	if (playing && !paused) { paused = 1; syn_release_chan(-1); syn_flush(); status("Paused"); return; }
	if (!playing && pos >= song.nev) seek_to(0);
	playing = 1; paused = 0;
	basewall = now(); basesong = songt;
	status("Playing");
}

static int open_song(const char *fn)
{
	struct song s;
	int c;
	if (song_load(&s, fn)) { status("%.40s: %s", fn, syn_err); return -1; }
	if (playing) transport_stop();
	song_free(&song);
	song = s;
	have_song = 1;
	strncpy(songpath, fn, sizeof songpath - 1);
	build_pattern();
	for (c = 0; c < 16; c++) vu[c] = 0;
	seek_to(0);
	status("Loaded %s: %ld events, %d tracks, %d:%02d", song.name, song.nev, song.ntrk, (int)song.len / 60, (int)song.len % 60);
	return 0;
}

static void transport_tick(void)
{
	double t;
	if (!playing || paused) return;
	t = basesong + (now() - basewall) * speed / 100.0;
	while (pos < song.nev && song.ev[pos].t <= t) {
		struct mev *e = &song.ev[pos++];
		syn_event(e);
		if ((e->st & 0xf0) == 0x90 && e->b && !chmute[e->st & 15] && (e->st & 15) != 9) {
			int c = e->st & 15;
			if (e->b > vu[c]) vu[c] = e->b;
		}
	}
	syn_flush();
	songt = t;
	if (pos >= song.nev && t > song.len + 1.5) {
		if (looping) { syn_release_chan(-1); seek_to(0); status("Loop"); }
		else { playing = 0; syn_release_chan(-1); syn_flush(); seek_to(0); status("End of song"); if (exit_at_end) quit = 1; }
	}
}

/* ---------------- drawing ---------------- */
static const char *nn[12] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
static const unsigned char chcol[16] = { LCYAN, LGREEN, YELLOW, LMAGENTA, LRED, LBLUE, WHITE, LCYAN,
					 LGREEN, YELLOW, LMAGENTA, LRED, LBLUE, WHITE, LCYAN, LGREEN };

static const char *menus[] = { "File", "Play", "Mixer", "Options", "Help" };
#define NMENU 5
static int menu_open = -1, menu_item;

static void draw_menubar(void)
{
	int i, x = 1;
	fill(0, 0, W, 1, ' ', A(BLACK, LGRAY));
	for (i = 0; i < NMENU; i++) {
		unsigned char a = (menu_open == i) ? A(WHITE, BLACK) : A(BLACK, LGRAY);
		at(x, 0, a); pr(" %s ", menus[i]);
		put(x + 1, 0, menus[i][0], menu_open == i ? A(YELLOW, BLACK) : A(RED, LGRAY));
		x += strlen(menus[i]) + 3;
	}
	at(W - 26, 0, A(BLUE, LGRAY)); s_("MWTRK " VERSION " Mwave SYN22K");
}

static void draw_info(void)
{
	int i, mm, ss, tm, ts, on = 0;
	unsigned char a = A(WHITE, BLUE);
	fill(0, 1, W, 1, ' ', a);
	at(1, 1, A(YELLOW, BLUE));
	pr("%-20.20s", have_song ? song.name : "(no song)");
	mm = (int)songt / 60; ss = (int)songt % 60;
	tm = have_song ? (int)song.len / 60 : 0; ts = have_song ? (int)song.len % 60 : 0;
	at(22, 1, a); pr("%2d:%02d/%d:%02d", mm, ss, tm, ts);
	at(35, 1, a); pr("BPM %3.0f", have_song ? tempo_at(songt) * speed / 100 : 0);
	at(44, 1, a); pr("Row %4ld", have_song ? cur_row() : 0);
	at(54, 1, A(LCYAN, BLUE)); s_("Vox ");
	for (i = 0; i < nv; i++) {
		int v = vo[i].on;
		on += v;
		put(58 + i, 1, v ? G_FULL : G_LIGHT, v ? A(chcol[vo[i].chan], BLUE) : A(CYAN, BLUE));
	}
	if (looping) { at(70, 1, A(LMAGENTA, BLUE)); s_("LOOP"); }
	at(75, 1, playing && !paused ? A(LGREEN, BLUE) : paused ? A(YELLOW, BLUE) : A(LRED, BLUE));
	s_(playing && !paused ? "PLAY" : paused ? "PAUS" : "STOP");
	(void)on;
}

#define PY 3		/* pattern rows start */
#define PH 11		/* pattern rows shown */
static void draw_pattern(void)
{
	long r0, r, cr = have_song ? cur_row() : 0;
	int c, y;
	unsigned char frame = A(CYAN, BLUE);
	/* header */
	fill(0, 2, W, 1, ' ', A(BLACK, CYAN));
	at(0, 2, A(BLACK, CYAN)); s_(" Row");
	for (c = 0; c < 16; c++) {
		unsigned char a = c == sel ? A(WHITE, BLUE) : chmute[c] ? A(DGRAY, CYAN) : A(BLACK, CYAN);
		at(5 + c * 4, 2, a);
		if (c == 9) s_("Drm "); else pr("Ch%02d", c + 1);
	}
	at(70, 2, A(BLACK, CYAN)); s_("  Pattern ");
	r0 = cr - PH / 2;
	for (y = 0; y < PH; y++) {
		int cur = (y == PH / 2);
		unsigned char bg = cur ? RED : BLACK, cbg;
		r = r0 + y;
		fill(0, PY + y, W, 1, ' ', A(LGRAY, bg));
		if (!have_song || r < 0 || r >= nrows) { put(4, PY + y, G_V, A(DGRAY, bg)); continue; }
		at(0, PY + y, cur ? A(WHITE, RED) : (r % 16 == 0) ? A(YELLOW, BLACK) : (r % 4 == 0) ? A(LGREEN, BLACK) : A(GREEN, BLACK));
		pr("%4ld", r);
		put(4, PY + y, G_V, A(DGRAY, bg));
		for (c = 0; c < 16; c++) {
			int n = pat_note[r * 16 + c];
			int x = 5 + c * 4;
			cbg = (c == sel && !cur) ? BLUE : bg;
			if (c == sel && !cur) fill(x, PY + y, 3, 1, ' ', A(LGRAY, BLUE));
			if (n) {
				int k = n - 1, v = pat_vel[r * 16 + c];
				unsigned char fg = chmute[c] ? DGRAY : v > 96 ? WHITE : v > 64 ? chcol[c] : (chcol[c] & 7);
				at(x, PY + y, A(fg, cbg));
				if (c == 9) pr("%3d", k);
				else pr("%s%d", nn[k % 12], k / 12 - 1);
			} else {
				put(x, PY + y, G_DOT, A(cur ? LRED : c == sel ? CYAN : DGRAY, cbg));
				put(x + 1, PY + y, G_DOT, A(cur ? LRED : c == sel ? CYAN : DGRAY, cbg));
				put(x + 2, PY + y, G_DOT, A(cur ? LRED : c == sel ? CYAN : DGRAY, cbg));
			}
		}
		put(69, PY + y, G_V, A(DGRAY, bg));
		if (r % 16 == 0) { at(71, PY + y, A(BROWN, bg)); pr("bar %ld", r / 16 + 1); }
	}
	(void)frame;
}

#define MY 14		/* mixer top */
static void draw_mixer(void)
{
	int c, j;
	unsigned char bg = BLUE;
	fill(0, MY, W, 8, ' ', A(LGRAY, bg));
	put(0, MY, G_TL, A(LCYAN, bg)); hline(1, MY, W - 2, A(LCYAN, bg)); put(W - 1, MY, G_TR, A(LCYAN, bg));
	at(3, MY, A(YELLOW, bg)); s_(" Mixer ");
	at(42, MY, A(LCYAN, bg)); pr(" Master %3ld%%  Transp %+3d  Tempo %3d%% ", gain * 100 / 0x7fff, transpose, speed);
	for (j = MY + 1; j < MY + 7; j++) { put(0, j, G_V, A(LCYAN, bg)); put(W - 1, j, G_V, A(LCYAN, bg)); }
	put(0, MY + 7, G_BL, A(LCYAN, bg)); hline(1, MY + 7, W - 2, A(LCYAN, bg)); put(W - 1, MY + 7, G_BR, A(LCYAN, bg));
	for (c = 0; c < 16; c++) {
		int x = 3 + c * 4 + (c >= 8 ? 1 : 0);
		int lvl = vu[c] * 4 / 127 + (vu[c] > 0);	/* 0..5 */
		int vb = chgain[c] * 4 / 100;			/* fader 0..6 */
		unsigned char hl = c == sel ? A(WHITE, BLACK) : A(LGRAY, bg);
		for (j = 0; j < 4; j++) {
			int y = MY + 4 - j;
			int on = lvl > j;
			unsigned char col = j >= 3 ? LRED : j >= 2 ? YELLOW : LGREEN;
			put(x, y, on ? G_FULL : G_LIGHT, on ? A(col, bg) : A(CYAN, bg));
			put(x + 1, y, vb > j ? G_LOW : ' ', A(chmute[c] ? DGRAY : chcol[c], bg));
		}
		at(x - 1, MY + 5, hl); pr("%3d", chgain[c]);
		at(x - 1, MY + 6, A(LGRAY, bg));
		if (saved_mute[c]) { at(x - 1, MY + 6, A(LRED, bg)); s_(" M "); }
		else if (solo == c) { at(x - 1, MY + 6, A(YELLOW, bg)); s_(" S "); }
		else if (have_song && song.used[c]) { at(x - 1, MY + 6, A(chcol[c], bg)); pr("%2d ", c + 1); }
		else { at(x - 1, MY + 6, A(DGRAY, bg)); pr("%2d ", c + 1); }
	}
	{	/* right panel: voices in use */
		int on = 0, i;
		for (i = 0; i < nv; i++) on += vo[i].on;
		put(68, MY + 1, G_V, A(CYAN, bg)); put(68, MY + 2, G_V, A(CYAN, bg)); put(68, MY + 3, G_V, A(CYAN, bg));
		put(68, MY + 4, G_V, A(CYAN, bg)); put(68, MY + 5, G_V, A(CYAN, bg)); put(68, MY + 6, G_V, A(CYAN, bg));
		at(70, MY + 1, A(LCYAN, bg)); s_("Voices");
		at(70, MY + 2, A(WHITE, bg)); pr("%2d of %2d", on, nv);
		at(70, MY + 4, A(LCYAN, bg)); s_("DSP");
		at(70, MY + 5, errident ? A(LRED, bg) : dsp_up ? A(LGREEN, bg) : A(DGRAY, bg));
		s_(errident ? "DMA err" : dsp_up ? "running" : "offline");
	}
}

static void draw_chaninfo(void)
{
	unsigned char a = A(BLACK, CYAN);
	int p = have_song ? song.prog[sel] : -1;
	fill(0, MY + 8, W, 1, ' ', a);
	at(1, MY + 8, A(WHITE, CYAN));
	pr("Ch %2d", sel + 1);
	at(8, MY + 8, a);
	if (sel == 9) s_("Drums (not played yet)");
	else pr("%-16s -> piano set", p >= 0 ? gm_names[p] : "Ac.Grand Piano");
	at(46, MY + 8, a);
	pr("notes %-5d vol %3d%% %s%s", have_song ? song.used[sel] : 0, chgain[sel], saved_mute[sel] ? "MUTE " : "", solo == sel ? "SOLO" : "");
}

static void draw_keys(void)
{
	static const char *k[] = { "Spc", "Play", "S", "Stop", "\x1b\x1a", "Chan", "\x18\x19", "Vol", "M", "Mute", "O", "Solo",
				   "F2", "Open", "F10", "Menu", "F1", "Help", "Q", "Quit", 0 };
	int i, x = 0;
	fill(0, MY + 9, W, 1, ' ', A(LGRAY, BLACK));
	for (i = 0; k[i]; i += 2) {
		at(x, MY + 9, A(BLACK, CYAN));
		if (!strcmp(k[i], "\x1b\x1a")) s_("<>"); else if (!strcmp(k[i], "\x18\x19")) s_("^v"); else s_(k[i]);
		at(cx, MY + 9, A(LGRAY, BLACK)); pr("%s ", k[i + 1]);
		x = cx;
	}
	fill(0, MY + 10, W, 1, ' ', A(LGRAY, BLACK));
	if (msg[0] && now() - msgt < 6) { at(1, MY + 10, A(YELLOW, BLACK)); pr("%.78s", msg); }
	else if (!dsp_up) { at(1, MY + 10, A(LRED, BLACK)); s_("No DSP (--nodsp): UI only"); }
	else { at(1, MY + 10, A(DGRAY, BLACK)); pr("DSP up, %d voices, %d samples, %lu notes played%s", nv, nbank, notes_played, errident ? ", DMA ERROR" : ""); }
}

/* ---------------- menus ---------------- */
struct mitem { const char *label; const char *key; int cmd; };
enum { C_OPEN = 1, C_RELOAD, C_QUIT, C_PLAY, C_STOP, C_REW, C_LOOP, C_MUTE, C_SOLO, C_UNMUTE, C_RESETVOL,
       C_VOICES, C_VOLUP, C_VOLDN, C_TRUP, C_TRDN, C_SPUP, C_SPDN, C_CHARSET, C_HELP, C_ABOUT, C_PANIC };
static const struct mitem m_file[] = { { "Open...", "F2", C_OPEN }, { "Reload", "Ctrl-R", C_RELOAD }, { "Quit", "Q", C_QUIT }, { 0, 0, 0 } };
static const struct mitem m_play[] = { { "Play/Pause", "Space", C_PLAY }, { "Stop", "S", C_STOP }, { "Rewind", "Home", C_REW },
				       { "Loop on/off", "L", C_LOOP }, { "Panic (all off)", "P", C_PANIC }, { 0, 0, 0 } };
static const struct mitem m_mix[] = { { "Mute channel", "M", C_MUTE }, { "Solo channel", "O", C_SOLO }, { "Unmute all", "U", C_UNMUTE },
				      { "Reset volumes", "R", C_RESETVOL }, { 0, 0, 0 } };
static const struct mitem m_opt[] = { { "Voices 4/8/12/16", "V", C_VOICES }, { "Master volume +", "+", C_VOLUP }, { "Master volume -", "-", C_VOLDN },
				      { "Transpose up", "]", C_TRUP }, { "Transpose down", "[", C_TRDN }, { "Tempo faster", ">", C_SPUP },
				      { "Tempo slower", "<", C_SPDN }, { "Charset", "C", C_CHARSET }, { 0, 0, 0 } };
static const struct mitem m_help[] = { { "Keys...", "F1", C_HELP }, { "About...", "", C_ABOUT }, { 0, 0, 0 } };
static const struct mitem *mlist[NMENU] = { m_file, m_play, m_mix, m_opt, m_help };

static int menu_x(int m) { int i, x = 1; for (i = 0; i < m; i++) x += strlen(menus[i]) + 3; return x; }

static void draw_menu(void)
{
	const struct mitem *it;
	int n, i, x, w = 0;
	if (menu_open < 0) return;
	it = mlist[menu_open];
	for (n = 0; it[n].label; n++) { int l = strlen(it[n].label) + strlen(it[n].key) + 4; if (l > w) w = l; }
	x = menu_x(menu_open) - 1;
	box(x, 1, w + 2, n + 2, A(BLACK, LGRAY), 0);
	for (i = 0; i < n; i++) {
		unsigned char a = i == menu_item ? A(WHITE, BLACK) : A(BLACK, LGRAY);
		fill(x + 1, 2 + i, w, 1, ' ', a);
		at(x + 2, 2 + i, a); s_(it[i].label);
		at(x + w - strlen(it[i].key), 2 + i, i == menu_item ? A(YELLOW, BLACK) : A(BLUE, LGRAY)); s_(it[i].key);
	}
}

/* ---------------- dialogs ---------------- */
static void draw_all(void);

static void text_dialog(const char *title, const char **lines)
{
	int n, i, w = 0, x, y;
	for (n = 0; lines[n]; n++) if ((int)strlen(lines[n]) > w) w = strlen(lines[n]);
	w += 4; x = (W - w) / 2; y = (H - n - 2) / 2;
	for (;;) {
		draw_all();
		box(x, y, w, n + 3, A(WHITE, BLUE), title);
		for (i = 0; i < n; i++) { at(x + 2, y + 1 + i, i == 0 ? A(YELLOW, BLUE) : A(LGRAY, BLUE)); s_(lines[i]); }
		at(x + w / 2 - 4, y + n + 1, A(BLACK, CYAN)); s_("  OK  ");
		present();
		{ int k = getkey(100); if (k == K_ENTER || k == K_ESC || k == ' ' || k == 'q') return; }
		transport_tick();
	}
}

static void help_dialog(void)
{
	static const char *l[] = {
		"Keys",
		"Space      play / pause          S        stop",
		"Home       rewind                L        loop on/off",
		"PgUp/PgDn  seek -/+ 1 bar        P        panic (all notes off)",
		"Left/Right select channel        Up/Down  channel volume",
		"M          mute channel          O        solo channel",
		"U          unmute all            R        reset volumes",
		"+ / -      master volume         [ / ]    transpose",
		"< / >      tempo                 V        voices 4/8/12/16",
		"F2         open file             C        charset (CP437/DEC/UTF-8)",
		"F10        menus                 Q        quit",
		"",
		"Channel 10 (drums) is not played yet; all melodic channels use",
		"IBM's piano samples. Up to 16 DSP voices.", 0 };
	text_dialog("Help", l);
}

static void about_dialog(void)
{
	static const char *l[] = {
		"MWTRK " VERSION,
		"MIDI tracker / mixer for the IBM Mwave DSP wavetable synth",
		"",
		"The DSP (SYN22K) does the synthesis; samples stream from host",
		"memory by ISA bus-master DMA. ThinkPad 755, Linux 2.2.",
		"", 0 };
	text_dialog("About", l);
}

struct dent { char name[256]; int dir; };
static int dcmp(const void *a, const void *b)
{
	const struct dent *x = a, *y = b;
	if (x->dir != y->dir) return y->dir - x->dir;
	return strcasecmp(x->name, y->name);
}

static char curdir[512] = ".";

static void open_dialog(void)
{
	static struct dent *ents;
	static int cap;
	int n, i, selp = 0, top = 0, x = 12, y = 3, w = 56, h = 18, rows = h - 4;
	for (;;) {
		DIR *d = opendir(curdir);
		struct dirent *e;
		n = 0;
		if (!d) { status("can't open %s", curdir); strcpy(curdir, "/"); continue; }
		while ((e = readdir(d))) {
			char p[1024];
			struct stat st;
			int isdir, l = strlen(e->d_name);
			if (!strcmp(e->d_name, ".")) continue;
			sprintf(p, "%s/%s", curdir, e->d_name);
			if (stat(p, &st)) continue;
			isdir = S_ISDIR(st.st_mode);
			if (!isdir && !(l > 4 && (!strcasecmp(e->d_name + l - 4, ".mid") || !strcasecmp(e->d_name + l - 4, ".rmi")))) continue;
			if (n == cap) { cap = cap ? cap * 2 : 128; ents = realloc(ents, cap * sizeof *ents); }
			strncpy(ents[n].name, e->d_name, 255); ents[n].name[255] = 0; ents[n].dir = isdir; n++;
		}
		closedir(d);
		qsort(ents, n, sizeof *ents, dcmp);
		if (selp >= n) selp = n - 1;
		if (selp < 0) selp = 0;
		for (;;) {
			int k;
			if (selp < top) top = selp;
			if (selp >= top + rows) top = selp - rows + 1;
			draw_all();
			box(x, y, w, h, A(WHITE, BLUE), "Open MIDI file");
			at(x + 2, y + 1, A(LCYAN, BLUE)); pr("%.*s", w - 4, curdir);
			for (i = 0; i < rows && top + i < n; i++) {
				struct dent *de = &ents[top + i];
				unsigned char a = top + i == selp ? A(BLACK, CYAN) : de->dir ? A(WHITE, BLUE) : A(YELLOW, BLUE);
				fill(x + 2, y + 2 + i, w - 4, 1, ' ', a);
				at(x + 3, y + 2 + i, a);
				if (de->dir) pr("[%.*s]", w - 9, de->name); else pr("%.*s", w - 7, de->name);
			}
			if (!n) { at(x + 3, y + 2, A(LGRAY, BLUE)); s_("(no .mid files)"); }
			at(x + 2, y + h - 2, A(LGRAY, BLUE)); s_("Enter open  Bksp up  Esc cancel");
			present();
			k = getkey(100);
			transport_tick();
			if (k == K_ESC) return;
			if (k == K_UP && selp > 0) selp--;
			else if (k == K_DOWN && selp < n - 1) selp++;
			else if (k == K_PGUP) selp = selp > rows ? selp - rows : 0;
			else if (k == K_PGDN) selp = selp + rows < n ? selp + rows : n - 1;
			else if (k == K_HOME) selp = 0;
			else if (k == K_END) selp = n - 1;
			else if (k == K_BS || (k == K_ENTER && n && ents[selp].dir)) {
				char p[1024];
				if (k == K_BS) sprintf(p, "%s/..", curdir); else sprintf(p, "%s/%s", curdir, ents[selp].name);
				if (!realpath(p, curdir)) strcpy(curdir, "/");
				selp = top = 0;
				break;
			} else if (k == K_ENTER && n) {
				char p[1024];
				sprintf(p, "%s/%s", curdir, ents[selp].name);
				if (!open_song(p)) { transport_play(); return; }
			} else if (k > 32 && k < 127) {	/* jump to first entry starting with the letter */
				for (i = 0; i < n; i++) if ((ents[i].name[0] | 32) == (k | 32)) { selp = i; break; }
			}
		}
	}
}

/* ---------------- commands ---------------- */
static void relink_voices(int n)
{
	int i;
	unsigned short z[VCBW];
	syn_all_off();
	nv = n;
	memset(z, 0, sizeof z);
	for (i = 0; i < nv; i++) {
		z[0] = (unsigned short)(i + 1 < nv ? vcb0 + 2 * VCBW * (i + 1) : 0);
		dwrn(vcb0 + 2 * VCBW * i, z, VCBW);
		vo[i].on = 0; vo[i].age = 0;
	}
	if (!syn_nodsp) dwr(sym("TASK.SYN22K.tcb"), (unsigned short)(0xaf + 0x174 * nv));
}

static void command(int cmd)
{
	int c;
	switch (cmd) {
	case C_OPEN: open_dialog(); break;
	case C_RELOAD: if (songpath[0]) { char p[512]; strcpy(p, songpath); open_song(p); } break;
	case C_QUIT: quit = 1; break;
	case C_PLAY: transport_play(); break;
	case C_STOP: transport_stop(); status("Stopped"); break;
	case C_REW: seek_to(0); status("Rewind"); break;
	case C_LOOP: looping = !looping; status("Loop %s", looping ? "on" : "off"); break;
	case C_PANIC: syn_all_off(); status("All notes off"); break;
	case C_MUTE: saved_mute[sel] = !saved_mute[sel]; apply_mute(); status("Channel %d %s", sel + 1, saved_mute[sel] ? "muted" : "unmuted"); break;
	case C_SOLO: solo = solo == sel ? -1 : sel; apply_mute(); status(solo >= 0 ? "Solo channel %d" : "Solo off", sel + 1); break;
	case C_UNMUTE: for (c = 0; c < 16; c++) saved_mute[c] = 0; solo = -1; apply_mute(); status("All channels on"); break;
	case C_RESETVOL: for (c = 0; c < 16; c++) { chgain[c] = 100; syn_relevel(c); } status("Channel volumes reset"); break;
	case C_VOICES: { int n = nv >= 16 ? 4 : nv + 4; relink_voices(n); status("%d voices", nv); } break;
	case C_VOLUP: gain = gain + 0x7fff / 20 > 0x7fff ? 0x7fff : gain + 0x7fff / 20; for (c = 0; c < 16; c++) syn_relevel(c); break;
	case C_VOLDN: gain = gain - 0x7fff / 20 < 0 ? 0 : gain - 0x7fff / 20; for (c = 0; c < 16; c++) syn_relevel(c); break;
	case C_TRUP: if (transpose < 12) { syn_release_chan(-1); transpose++; } break;
	case C_TRDN: if (transpose > -24) { syn_release_chan(-1); transpose--; } break;
	case C_SPUP: if (speed < 200) { basesong = songt; basewall = now(); speed += 5; } break;
	case C_SPDN: if (speed > 25) { basesong = songt; basewall = now(); speed -= 5; } break;
	case C_CHARSET: mode = (mode + 1) % 3; emit(mode == M_CP437 ? "\033(U" : "\033(B"); force = 1; status("Charset %s", mode_name[mode]); break;
	case C_HELP: help_dialog(); break;
	case C_ABOUT: about_dialog(); break;
	}
	syn_flush();
}

static void draw_all(void)
{
	draw_menubar();
	draw_info();
	draw_pattern();
	draw_mixer();
	draw_chaninfo();
	draw_keys();
	draw_menu();
}

static void menu_key(int k)
{
	int n;
	for (n = 0; mlist[menu_open][n].label; n++) ;
	if (k == K_LEFT) { menu_open = (menu_open + NMENU - 1) % NMENU; menu_item = 0; }
	else if (k == K_RIGHT) { menu_open = (menu_open + 1) % NMENU; menu_item = 0; }
	else if (k == K_UP) menu_item = (menu_item + n - 1) % n;
	else if (k == K_DOWN) menu_item = (menu_item + 1) % n;
	else if (k == K_ESC || k == K_F10) menu_open = -1;
	else if (k == K_ENTER) { int cmd = mlist[menu_open][menu_item].cmd; menu_open = -1; command(cmd); }
}

static void key(int k)
{
	double bar;
	if (menu_open >= 0) { menu_key(k); return; }
	bar = have_song ? 4.0 * 60.0 / tempo_at(songt) : 2;
	switch (k) {
	case ' ': command(C_PLAY); break;
	case 's': case 'S': command(C_STOP); break;
	case K_HOME: command(C_REW); break;
	case K_PGUP: if (have_song) seek_to(songt - bar); break;
	case K_PGDN: if (have_song) seek_to(songt + bar); break;
	case K_LEFT: sel = (sel + 15) % 16; break;
	case K_RIGHT: case '\t': sel = (sel + 1) % 16; break;
	case K_UP: if (chgain[sel] < 150) { chgain[sel] += 5; syn_relevel(sel); syn_flush(); } break;
	case K_DOWN: if (chgain[sel] > 0) { chgain[sel] -= 5; syn_relevel(sel); syn_flush(); } break;
	case 'm': case 'M': command(C_MUTE); break;
	case 'o': case 'O': command(C_SOLO); break;
	case 'u': case 'U': command(C_UNMUTE); break;
	case 'r': case 'R': command(C_RESETVOL); break;
	case 'l': case 'L': command(C_LOOP); break;
	case 'p': case 'P': command(C_PANIC); break;
	case 'v': case 'V': command(C_VOICES); break;
	case '+': case '=': command(C_VOLUP); break;
	case '-': case '_': command(C_VOLDN); break;
	case ']': command(C_TRUP); break;
	case '[': command(C_TRDN); break;
	case '>': case '.': command(C_SPUP); break;
	case '<': case ',': command(C_SPDN); break;
	case 'c': case 'C': command(C_CHARSET); break;
	case 18: command(C_RELOAD); break;		/* Ctrl-R */
	case 12: force = 1; break;			/* Ctrl-L */
	case K_F1: command(C_HELP); break;
	case K_F2: command(C_OPEN); break;
	case K_F10: menu_open = 0; menu_item = 0; break;
	case 'f': case 'F': menu_open = 0; menu_item = 0; break;
	case 'q': case 'Q': case 3: case K_ESC: quit = 1; break;
	}
}

static void onsig(int s) { (void)s; quit = 1; }

static int dsp_ctl(const char *what)
{
	char cmd[256];
	sprintf(cmd, "%s %s", SYNCTL, what);
	return system(cmd);
}

int main(int argc, char **argv)
{
	const char *dir = "/opt/mwave/samples", *symf = "/opt/mwave/syn/syni.sym", *start = 0, *t = getenv("TERM"), *l = getenv("LANG");
	int i, k;
	double lastdraw = 0, lastvu = 0;
	mode = t && !strncmp(t, "linux", 5) ? M_CP437 : (l && (strstr(l, "UTF") || strstr(l, "utf"))) ? M_UTF8 : M_DEC;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--nodsp")) syn_nodsp = 1;
		else if (!strcmp(argv[i], "-x")) exit_at_end = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) nv = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-d") && i + 1 < argc) dir = argv[++i];
		else if (!strcmp(argv[i], "-s") && i + 1 < argc) symf = argv[++i];
		else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
			i++;
			mode = !strcmp(argv[i], "utf8") ? M_UTF8 : !strcmp(argv[i], "dec") ? M_DEC : M_CP437;
		} else if (argv[i][0] == '-') {
			fprintf(stderr, "usage: mwtrk [-x] [-n VOICES] [-m cp437|dec|utf8] [--nodsp] [FILE.MID | DIR]\n");
			return 2;
		} else start = argv[i];
	}
	if (!isatty(0)) { fprintf(stderr, "mwtrk: needs a terminal\n"); return 1; }
	if (!syn_nodsp) {
		if (getuid()) { fprintf(stderr, "mwtrk: run as root (or --nodsp)\n"); return 1; }
		fprintf(stderr, "Starting the Mwave DSP...\n");
		if (dsp_ctl("up")) { fprintf(stderr, "mwtrk: DSP setup failed (see /tmp/mwsynctl.log)\n"); return 1; }
		dsp_up = 1;
	}
	if (syn_init(symf, dir)) {
		fprintf(stderr, "mwtrk: %s\n", syn_err);
		if (dsp_up) dsp_ctl("down");
		return 1;
	}
	signal(SIGTERM, onsig); signal(SIGHUP, onsig); signal(SIGINT, onsig);
	if (access("/root/midisamples", R_OK) == 0) strcpy(curdir, "/root/midisamples");
	else if (!getcwd(curdir, sizeof curdir)) strcpy(curdir, "/");
	term_on();
	if (start) {
		struct stat st;
		if (!stat(start, &st) && S_ISDIR(st.st_mode)) { if (!realpath(start, curdir)) strcpy(curdir, start); open_dialog(); }
		else if (!open_song(start)) transport_play();
	} else status("F2 opens a MIDI file, F1 shows the keys, F10 the menus");
	while (!quit) {
		double tn;
		int wait = 30;
		if (playing && !paused && pos < song.nev) {
			double dt = (song.ev[pos].t - (basesong + (now() - basewall) * speed / 100.0)) * 100.0 / speed;
			wait = dt <= 0 ? 0 : dt * 1000 < 30 ? (int)(dt * 1000) : 30;
		}
		k = getkey(wait);
		transport_tick();
		if (k) { key(k); while ((k = getkey(0))) key(k); }
		tn = now();
		if (tn - lastvu > 0.05) {
			int c, d = (int)((tn - lastvu) * 160);
			for (c = 0; c < 16; c++) vu[c] = vu[c] > d ? vu[c] - d : 0;
			lastvu = tn;
		}
		if (tn - lastdraw > 0.07 || k) { draw_all(); present(); lastdraw = tn; }
	}
	syn_all_off();
	term_off();
	if (dsp_up) { fprintf(stderr, "Stopping the Mwave DSP...\n"); dsp_ctl("down"); }
	fprintf(stderr, "%lu notes played%s\n", notes_played, errident ? " (DSP DMA error seen)" : "");
	return 0;
}
