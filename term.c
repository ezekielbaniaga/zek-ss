/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "ss.h"

#define NHIST 256
#define LINELEN 200
#define PAD 4
#define GLIDE 2.0		/* seconds for the panes to reach a new arrangement */
#define MON 2			/* pane contents: the two sessions, then the monitor */
#define PICK(a) (a)[rnd() % (sizeof(a) / sizeof((a)[0]))]

enum { C_BG, C_DIM, C_TEXT, C_BRIGHT, C_ACCENT, C_WARN, NCOLORS };

static const unsigned int rgb[NCOLORS] = {
	0x070d0f, 0x2c4a51, 0x5a8790, 0xbcefff, 0x00e5ff, 0xd9a650
};

/* A line is drawn in two colours: the first plen chars in c1, the rest in c2. */
struct line {
	char text[LINELEN];
	unsigned char len, plen, c1, c2;
};

enum { PROMPTING, TYPING, RUNNING };
enum {
	P_MAKE, P_DMESG, P_TRACK_EARTH, P_TRACK_MARS, P_PING, P_XXD, P_GIT, P_RSYNC,
	P_UPTIME, P_MARSCLOCK, P_SPACEWX, P_DSN, P_SENSORS, P_CHRONY, NPROGS
};

static const struct {
	const char *cmd;
	int weight, min, max;	/* lines of output */
	int every, burst;	/* frames between steps, lines per step */
} progs[NPROGS] = {
	[P_MAKE]        = { "make -j8", 2, 40, 120, 1, 2 },
	[P_DMESG]       = { "dmesg -w", 2, 14, 28, 8, 1 },
	[P_TRACK_EARTH] = { "orbitctl track --body earth --follow", 2, 16, 32, 10, 1 },
	[P_TRACK_MARS]  = { "orbitctl track --body mars --follow", 2, 16, 32, 10, 1 },
	[P_PING]        = { "ping -c 12 -i 0.3 10.0.4.1", 1, 17, 17, 9, 1 },
	[P_XXD]         = { "xxd -l 768 /dev/urandom", 1, 48, 48, 1, 3 },
	[P_GIT]         = { "git log --oneline -n 20", 1, 20, 20, 1, 4 },
	[P_RSYNC]       = { "rsync -a --info=progress2 ~/data/ nas:/backup/data/", 1, 60, 90, 3, 1 },
	[P_UPTIME]      = { "uptime", 1, 1, 1, 1, 1 },
	[P_MARSCLOCK]   = { "marsclock --site jezero", 2, 7, 7, 2, 1 },
	[P_SPACEWX]     = { "spacewx --now", 2, 6, 6, 3, 1 },
	[P_DSN]         = { "dsn status --target mars", 2, 7, 7, 4, 1 },
	[P_SENSORS]     = { "sensors", 1, 11, 11, 1, 2 },
	[P_CHRONY]      = { "chronyc tracking", 1, 13, 13, 1, 3 },
};

/* One shell session, running in its own pane. */
struct session {
	struct line hist[NHIST];
	long n;			/* lines so far; the last one is still being written */
	long drawn;		/* n when the pixmap was last brought up to date */
	long dirty;		/* first line that needs drawing again */
	int mode, prog, i, count, wait, pos, cursor, sat;
	long frame, start;	/* start: frames spent filling the screen at launch */
	double ktime, total;
	int updays;
	const char *prompt;
	int x, w;		/* the pane, in pixels */
};

static struct session S[2], *T = &S[0];

static struct {
	Pixmap pm;
	int w, h, lh, rows, cw, bar;
	int npanes, nsess, active;
	int mon_x, mon_w;	/* the monitor pane, if there is one */
	int order[3];		/* what each pane shows, left to right */
	int z[3];		/* drawing order while they glide: the farthest mover on top */
	double frac[2];		/* widths of all but the last pane, as parts of the screen */
	struct {
		double l, r, sl, sr, dl, dr;	/* border x now, at the start and at the end */
	} pane[3];
	int top;		/* how much of the status bar is above the panes, in pixels */
	int bar_up;		/* the bar is at the top, or headed there */
	double top_from;
	int gliding;
	double glide_start;
	unsigned long pix[NCOLORS], bar_bg;
	time_t last;
} V;

static void mark(long i)
{
	if (i < T->dirty)
		T->dirty = i;
}

static struct line *cur(void)
{
	return &T->hist[(T->n - 1) % NHIST];
}

static struct line *newline(int c)
{
	struct line *l = &T->hist[T->n % NHIST];

	l->len = l->plen = 0;
	l->c1 = l->c2 = c;
	mark(T->n++);
	return l;
}

static void append(const char *s)
{
	struct line *l = cur();

	while (*s && l->len < LINELEN - 1)
		l->text[l->len++] = *s++;
	mark(T->n - 1);
}

static struct line *print(int c, const char *fmt, ...)
{
	char buf[LINELEN];
	va_list ap;
	struct line *l = newline(c);

	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	append(buf);
	return l;
}

static void split(struct line *l, int plen, int c1)
{
	l->plen = plen;
	l->c1 = c1;
}

static void out_make(int i, int n)
{
	static const char *dirs[] = {
		"kernel/sched", "net/ipv4", "drivers/gpu/drm/amd/amdgpu", "fs/ext4",
		"mm", "sound/core", "crypto", "lib", "drivers/net/wireless/ath",
		"arch/x86/kernel", "block", "drivers/usb/host", "security/apparmor",
	};
	static const char *files[] = {
		"core", "fair", "tcp_input", "amdgpu_vm", "inode", "page_alloc", "pcm",
		"aes_generic", "rbtree", "namei", "dma_fence", "skbuff", "irq", "timer",
		"signal", "ring_buffer", "xhci_ring", "blk_mq", "lsm", "extents",
	};
	const char *d = PICK(dirs), *f = PICK(files);

	if (i == n - 1)
		print(C_BRIGHT, "Kernel: arch/x86/boot/bzImage is ready  (#%d)", 40 + rnd() % 60);
	else if (rnd() % 40 == 0)
		print(C_WARN, "%s/%s.c:%d:%d: warning: unused variable 'ret' [-Wunused-variable]",
		      d, f, 100 + rnd() % 900, 6 + rnd() % 10);
	else if (rnd() % 12 == 0)
		split(print(C_TEXT, "  LD [M]  %s/%s.ko", d, f), 10, C_DIM);
	else
		split(print(C_TEXT, "  CC      %s/%s.o", d, f), 10, C_DIM);
}

static void out_dmesg(int i, int n)
{
	/* A leading '!' marks a warning. */
	static const char *msgs[] = {
		"usb 1-%d: new high-speed USB device number %d using xhci_hcd",
		"amdgpu 0000:05:00.0: amdgpu: SMU is resumed successfully!",
		"[drm] ring gfx uses VM inv eng 0 on hub 0",
		"EXT4-fs (nvme0n1p2): re-mounted. Quota mode: none.",
		"IPv6: ADDRCONF(NETDEV_CHANGE): wlan0: link becomes ready",
		"wlan0: associated",
		"r8169 0000:02:00.0 enp2s0: Link is Up - 1Gbps/Full - flow control rx/tx",
		"nvme nvme0: %d/0/0 default/read/poll queues",
		"kauditd_printk_skb: %d callbacks suppressed",
		"input: USB Receiver as /devices/pci0000:00/0000:00:08.1/usb1/1-%d/input/input%d",
		"orbit_rf 0000:03:00.0: downlink locked on ch %d, snr %d dB",
		"zram0: detected capacity change from 0 to 16777216",
		"!perf: interrupt took too long (2504 > 2500), lowering kernel.perf_event_max_sample_rate to 79750",
		"!usb 1-%d: device descriptor read/64, error -%d",
		"!orbit_rf 0000:03:00.0: uplink retry %d on ch %d",
	};
	const char *m = PICK(msgs);
	char buf[LINELEN];
	struct line *l;

	if (i == n - 1) {
		print(C_TEXT, "^C");
		return;
	}
	T->ktime += 0.05 + rndf() * 4;
	snprintf(buf, sizeof buf, m + (*m == '!'), (int)(rnd() % 8 + 1), (int)(rnd() % 60 + 4));
	l = print(*m == '!' ? C_WARN : C_TEXT, "[%12.6f] %s", T->ktime, buf);
	split(l, 15, C_DIM);
}

static void out_track(int body, int i, int n)
{
	char buf[LINELEN];

	if (i == 0)
		print(C_DIM, "ID    NAME           LAT       LON   ALT km  VEL km/s   LINK");
	else if (i == n - 1)
		print(C_TEXT, "^C");
	else if (planet_telemetry(body, (double)(T->frame - T->start) / FPS, buf, sizeof buf, T->sat++))
		split(print(C_TEXT, "%s", buf), 5, C_ACCENT);
	else
		print(C_DIM, "%s", buf);
}

static void out_ping(int i)
{
	if (i == 0)
		print(C_TEXT, "PING 10.0.4.1 (10.0.4.1) 56(84) bytes of data.");
	else if (i <= 12)
		print(C_TEXT, "64 bytes from 10.0.4.1: icmp_seq=%d ttl=64 time=%.3f ms",
		      i, 0.3 + rndf() * 1.4);
	else if (i == 13)
		print(C_TEXT, "%s", "");
	else if (i == 14)
		print(C_BRIGHT, "--- 10.0.4.1 ping statistics ---");
	else if (i == 15)
		print(C_TEXT, "12 packets transmitted, 12 received, 0%% packet loss, time %dms",
		      3300 + (int)(rnd() % 60));
	else
		print(C_TEXT, "rtt min/avg/max/mdev = 0.%03d/0.%03d/1.%03d/0.%03d ms",
		      (int)(rnd() % 300 + 300), (int)(rnd() % 300 + 650),
		      (int)(rnd() % 700), (int)(rnd() % 300 + 200));
}

static void out_xxd(int i)
{
	char buf[LINELEN], *p = buf;
	int k;

	p += sprintf(p, "%08x: ", i * 16);
	for (k = 0; k < 8; k++)
		p += sprintf(p, "%04x ", rnd() & 0xffff);
	*p++ = ' ';
	for (k = 0; k < 16; k++) {
		int c = rnd() % 160;

		*p++ = c >= 32 && c < 127 ? c : '.';
	}
	*p = '\0';
	split(print(C_TEXT, "%s", buf), 9, C_DIM);
}

static void out_git(void)
{
	static const char *verbs[] = {
		"Fix", "Add", "Rework", "Drop", "Tune", "Handle", "Cache", "Guard against",
		"Simplify", "Log",
	};
	static const char *things[] = {
		"orbit propagator drift", "telemetry frame decoder", "race in uplink queue",
		"stale TLE cache", "antenna slew limits", "checksum on downlink frames",
		"ground station handoff", "clock skew after resume", "packet reassembly",
		"solar panel current readings", "eclipse power budget", "beacon timeout",
	};

	split(print(C_TEXT, "%07x %s %s", rnd() & 0xfffffff, PICK(verbs), PICK(things)),
	      7, C_ACCENT);
}

static void commas(char *buf, size_t n, double v)
{
	char tmp[32];
	int len, k = 0;

	len = snprintf(tmp, sizeof tmp, "%.0f", v);
	for (int i = 0; i < len && (size_t)k < n - 1; i++) {
		if (i && (len - i) % 3 == 0)
			buf[k++] = ',';
		buf[k++] = tmp[i];
	}
	buf[k] = '\0';
}

/* rsync rewrites one progress line in place, like a carriage return would. */
static void out_rsync(int i, int n)
{
	char bytes[32], buf[LINELEN];
	double pct = (i + 1.0) / n, speed = 80 + rndf() * 30;
	int left;

	if (i == 0) {
		T->total = 2e9 + rndf() * 6e9;
		newline(C_TEXT);
	}
	left = (1 - pct) * T->total / (speed * 1e6);
	commas(bytes, sizeof bytes, T->total * pct);
	snprintf(buf, sizeof buf, "%15s %3d%%  %6.2fMB/s    %d:%02d:%02d", bytes,
		 (int)(pct * 100), speed, left / 3600, left / 60 % 60, left % 60);
	if (i == n - 1)
		snprintf(buf + strlen(buf), sizeof buf - strlen(buf), " (xfr#%d, to-chk=0/%d)",
			 n * 7, n * 9);
	cur()->len = 0;
	append(buf);
}

static void out_uptime(void)
{
	time_t now = time(NULL);
	struct tm tm;

	localtime_r(&now, &tm);
	print(C_TEXT, " %02d:%02d:%02d up %d days, %2d:%02d,  1 user,  load average: %.2f, %.2f, %.2f",
	      tm.tm_hour, tm.tm_min, tm.tm_sec, T->updays, (int)(rnd() % 24), (int)(rnd() % 60),
	      rndf() * 0.4, rndf() * 0.3 + 0.1, rndf() * 0.2 + 0.1);
}

/* Label in dim, value in the line's own colour, like most tools' key: value output. */
static void field(int c, int plen, const char *fmt, ...)
{
	char buf[LINELEN];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	split(print(c, "%s", buf), plen, C_DIM);
}

static void out_marsclock(int i)
{
	static const char *seasons[] = { "spring", "summer", "autumn", "winter" };
	const struct astro *a = &astro;
	char hms[16];
	int s = (int)(a->ls / 90) % 4, lt = a->owlt;

	switch (i) {
	case 0: field(C_BRIGHT, 13, "MSD          %.5f", a->msd); break;
	case 1: fmt_hms(hms, sizeof hms, a->mtc);
		field(C_BRIGHT, 13, "MTC          %s", hms); break;
	case 2: field(C_TEXT, 13, "Ls           %.2f deg  (MY %d)", a->ls, a->my); break;
	case 3: field(C_TEXT, 13, "season       northern %s, southern %s",
		      seasons[s], seasons[(s + 2) % 4]); break;
	case 4: field(C_TEXT, 13, "site         Jezero crater  18.44N 77.45E"); break;
	case 5: fmt_hms(hms, sizeof hms, a->lmst);
		field(C_TEXT, 13, "local        sol %d, LMST %s", a->sol, hms); break;
	default: field(C_TEXT, 13, "light time   %dm %02ds  (%.4f AU)", lt / 60, lt % 60, a->mars_au);
	}
}

static void out_spacewx(int i)
{
	const struct astro *a = &astro;
	double x = a->xray;
	char cls = x < -7 ? 'A' : x < -6 ? 'B' : x < -5 ? 'C' : x < -4 ? 'M' : 'X';
	const char *storm = a->kp < 4 ? "quiet" : a->kp < 5 ? "active" : "G1 storm";

	switch (i) {
	case 0: print(C_DIM, "L1 solar wind monitor, 1 min average"); break;
	case 1: field(C_TEXT, 11, "speed      %.0f km/s", a->wind); break;
	case 2: field(C_TEXT, 11, "density    %.1f p/cm3", a->density); break;
	case 3: field(a->bz < -8 ? C_WARN : C_TEXT, 11, "Bz (GSM)   %+.1f nT", a->bz); break;
	case 4: field(a->kp >= 5 ? C_WARN : C_TEXT, 11, "Kp         %.2f  (%s)", a->kp, storm); break;
	default: field(C_TEXT, 11, "F10.7      %.0f sfu   X-ray %c%.1f", a->f107, cls,
		       pow(10, x - floor(x)));
	}
}

static void out_dsn(int i)
{
	static const char *sites[][2] = {
		{ "DSS-14", "GOLDSTONE" }, { "DSS-43", "CANBERRA" }, { "DSS-63", "MADRID" },
		{ "DSS-26", "GOLDSTONE" }, { "DSS-55", "MADRID" },
	};
	static const char *craft[] = { "MRO", "MAVEN", "TGO", "M2020", "ODY" };
	static const char *rates[] = { "6.0 Mb/s", "2.0 Mb/s", "512 kb/s", "160 b/s", "2.0 kb/s" };
	int rt = 2 * astro.owlt;

	if (i == 0) {
		print(C_DIM, "ANT     SITE        TARGET  BAND  RATE       DIR    RTLT");
	} else if (i <= 5) {
		int k = (i - 1 + T->sat++) % 5;

		split(print(C_TEXT, "%-7s %-11s %-7s X     %-10s %-6s %dm%02ds",
			    sites[i - 1][0], sites[i - 1][1], craft[k], rates[rnd() % 5],
			    rnd() % 3 ? "DOWN" : "UP", rt / 60, rt % 60), 7, C_ACCENT);
	} else {
		print(C_DIM, "5 links, Earth-Mars %.3f AU", astro.mars_au);
	}
}

static void out_sensors(int i)
{
	double t = host.temp > 0 ? host.temp : 45 + rndf() * 8;

	switch (i) {
	case 0: print(C_BRIGHT, "k10temp-pci-00c3"); break;
	case 1: case 5: print(C_TEXT, "Adapter: PCI adapter"); break;
	case 2: field(C_TEXT, 7, "Tctl:         %+.1f\xb0" "C", t); break;
	case 3: case 10: print(C_TEXT, "%s", ""); break;
	case 4: print(C_BRIGHT, "amdgpu-pci-0500"); break;
	case 6: field(C_TEXT, 7, "vddgfx:      %4d mV", 750 + (int)(rnd() % 300)); break;
	case 7: field(C_TEXT, 7, "vddnb:       %4d mV", 700 + (int)(rnd() % 200)); break;
	case 8: field(C_TEXT, 7, "edge:         %+.1f\xb0" "C", t - 3 + rndf() * 2); break;
	default: field(C_TEXT, 7, "PPT:          %5.2f W", 4 + rndf() * 9); break;
	}
}

static void out_chrony(int i)
{
	char when[40];
	time_t now = time(NULL) - rnd() % 60;
	struct tm tm;

	gmtime_r(&now, &tm);
	strftime(when, sizeof when, "%a %b %d %H:%M:%S %Y", &tm);
	switch (i) {
	case 0: field(C_TEXT, 18, "Reference ID    : C0A8010A (gps.lan)"); break;
	case 1: field(C_TEXT, 18, "Stratum         : 2"); break;
	case 2: field(C_TEXT, 18, "Ref time (UTC)  : %s", when); break;
	case 3: field(C_TEXT, 18, "System time     : 0.%09d seconds %s of NTP time",
		      (int)(rnd() % 90000), rnd() % 2 ? "fast" : "slow"); break;
	case 4: field(C_TEXT, 18, "Last offset     : %+.9f seconds", (rndf() - 0.5) * 1e-4); break;
	case 5: field(C_TEXT, 18, "RMS offset      : %.9f seconds", rndf() * 1e-4); break;
	case 6: field(C_TEXT, 18, "Frequency       : %.3f ppm slow", 2 + rndf() * 8); break;
	case 7: field(C_TEXT, 18, "Residual freq   : %+.3f ppm", (rndf() - 0.5) * 0.02); break;
	case 8: field(C_TEXT, 18, "Skew            : %.3f ppm", rndf() * 0.05); break;
	case 9: field(C_TEXT, 18, "Root delay      : %.9f seconds", 0.0003 + rndf() * 0.001); break;
	case 10: field(C_TEXT, 18, "Root dispersion : %.9f seconds", 0.0001 + rndf() * 0.0004); break;
	case 11: field(C_TEXT, 18, "Update interval : %.1f seconds", 64.0 + (rnd() % 4) * 64); break;
	default: field(C_TEXT, 18, "Leap status     : Normal");
	}
}

static void output(void)
{
	int i = T->i, n = T->count;

	switch (T->prog) {
	case P_MAKE:   out_make(i, n); break;
	case P_DMESG:  out_dmesg(i, n); break;
	case P_TRACK_EARTH: out_track(EARTH, i, n); break;
	case P_TRACK_MARS:  out_track(MARS, i, n); break;
	case P_PING:   out_ping(i); break;
	case P_XXD:    out_xxd(i); break;
	case P_GIT:    out_git(); break;
	case P_RSYNC:  out_rsync(i, n); break;
	case P_UPTIME: out_uptime(); break;
	case P_MARSCLOCK: out_marsclock(i); break;
	case P_SPACEWX: out_spacewx(i); break;
	case P_DSN:    out_dsn(i); break;
	case P_SENSORS: out_sensors(i); break;
	case P_CHRONY: out_chrony(i); break;
	}
}

static int pick_prog(void)
{
	int sum = 0, k, r;

	for (k = 0; k < NPROGS; k++)
		sum += progs[k].weight;
	r = rnd() % sum;
	for (k = 0; r >= progs[k].weight; k++)
		r -= progs[k].weight;
	return k;
}

/* Advance the fake session by one frame. */
static void step(void)
{
	const char *cmd;
	char c[2] = { 0, 0 };
	int k;

	T->frame++;
	if (T->wait > 0) {
		T->wait--;
		return;
	}
	switch (T->mode) {
	case PROMPTING:
		split(print(C_BRIGHT, "%s", T->prompt), strlen(T->prompt), C_ACCENT);
		T->prog = pick_prog();
		T->pos = 0;
		T->mode = TYPING;
		V.active = T - S;
		T->wait = 20 + rnd() % 70;
		break;
	case TYPING:
		cmd = progs[T->prog].cmd;
		if (cmd[T->pos]) {
			c[0] = cmd[T->pos++];
			append(c);
			T->wait = 1 + rnd() % 4 + (c[0] == ' ' && rnd() % 3 == 0) * 6;
		} else {
			T->mode = RUNNING;
			T->i = 0;
			T->count = progs[T->prog].min + rnd() % (progs[T->prog].max - progs[T->prog].min + 1);
			T->wait = 6;
		}
		break;
	case RUNNING:
		for (k = 0; k < progs[T->prog].burst && T->i < T->count; k++, T->i++)
			output();
		if (T->i == T->count) {
			T->mode = PROMPTING;
			T->wait = 3;
		} else if (T->prog == P_DMESG) {
			T->wait = rnd() % (2 * progs[T->prog].every);
		} else {
			T->wait = progs[T->prog].every - 1;
		}
		break;
	}
}

static void draw_row(struct ss *s, int row, long i)
{
	struct line *l = &T->hist[i % NHIST];
	int x = T->x + PAD, y = V.top + PAD + row * V.lh, room = (T->w - 2 * PAD) / V.cw;
	int len = l->len < room ? l->len : room, plen = l->plen < len ? l->plen : len;

	/* Long lines are cut at the pane border, as tmux does. */
	XSetForeground(s->dpy, s->gc, V.pix[C_BG]);
	XFillRectangle(s->dpy, V.pm, s->gc, T->x, y, T->w, V.lh);
	if (plen) {
		XSetForeground(s->dpy, s->gc, V.pix[l->c1]);
		XDrawString(s->dpy, V.pm, s->gc, x, y + s->font->ascent, l->text, plen);
		x += XTextWidth(s->font, l->text, plen);
	}
	if (len > plen) {
		XSetForeground(s->dpy, s->gc, V.pix[l->c2]);
		XDrawString(s->dpy, V.pm, s->gc, x, y + s->font->ascent, l->text + plen, len - plen);
		x += XTextWidth(s->font, l->text + plen, len - plen);
	}
	if (i == T->n - 1 && T->cursor && len < room) {
		XSetForeground(s->dpy, s->gc, V.pix[C_ACCENT]);
		XFillRectangle(s->dpy, V.pm, s->gc, x, y, V.cw, V.lh - 1);
	}
}

static void add_rect(Region r, int x, int y, int w, int h)
{
	XRectangle rect = { x, y, w, h };

	if (w > 0 && h > 0)
		XUnionRectWithRegion(&rect, r, r);
}

/* A pane's content sits half a character in from the border lines at l and r. */
static void pane_box(int c, int *x, int *w)
{
	int l = V.pane[c].l + 0.5, r = V.pane[c].r + 0.5, gl = V.cw / 2 + 1, gr = V.cw / 2;

	*x = l + (l < gl ? l : gl);
	*w = r - (V.w - r < gr ? V.w - r : gr) - *x;
}

static void apply_panes(void)
{
	for (int i = 0; i < V.npanes; i++) {
		int c = V.order[i];

		if (c == MON)
			pane_box(c, &V.mon_x, &V.mon_w);
		else
			pane_box(c, &S[c].x, &S[c].w);
	}
}

static void pane_lines(struct ss *s, int c, unsigned long pix, Region r)
{
	int l = V.pane[c].l + 0.5, rr = V.pane[c].r + 0.5;

	XSetForeground(s->dpy, s->gc, pix);
	if (l > 0) {
		XFillRectangle(s->dpy, V.pm, s->gc, l, V.top, 1, V.h - V.bar);
		add_rect(r, l, V.top, 1, V.h - V.bar);
	}
	if (rr < V.w) {
		XFillRectangle(s->dpy, V.pm, s->gc, rr, V.top, 1, V.h - V.bar);
		add_rect(r, rr, V.top, 1, V.h - V.bar);
	}
}

/* tmux colours the border beside the active pane. */
static void draw_borders(struct ss *s, Region r)
{
	for (int i = 0; i < V.npanes; i++)
		pane_lines(s, V.order[i], V.pix[C_DIM], r);
	if (V.npanes > 1)
		pane_lines(s, V.active, V.pix[C_ACCENT], r);
}

/* Redraw every pane where it is now, the ones moving farthest last, over the others. */
static void draw_panes(struct ss *s, Region r)
{
	XSetForeground(s->dpy, s->gc, V.pix[C_BG]);
	XFillRectangle(s->dpy, V.pm, s->gc, 0, V.top, V.w, V.h - V.bar);
	for (int i = 0; i < V.npanes; i++) {
		int c = V.z[i], l = V.pane[c].l + 0.5, rr = V.pane[c].r + 0.5;

		XSetForeground(s->dpy, s->gc, V.pix[C_BG]);
		XFillRectangle(s->dpy, V.pm, s->gc, l, V.top, rr - l + 1, V.h - V.bar);
		if (c == MON) {
			mon_draw(s, V.pm, V.mon_x, V.top, V.mon_w, V.h - V.bar);
		} else {
			long top;

			T = &S[c];
			top = T->n - V.rows;
			for (long j = top; j < T->n; j++)
				draw_row(s, j - top, j);
			T->drawn = T->n;
			T->dirty = LONG_MAX;
		}
		if (V.gliding)
			pane_lines(s, c, V.pix[c == V.active ? C_ACCENT : C_DIM], r);
	}
	if (!V.gliding)
		draw_borders(s, r);
	add_rect(r, 0, V.top, V.w, V.h - V.bar);
}

static void draw_bar(struct ss *s, Region r)
{
	static const char *names[] = { "ops", "dsn" };
	char left[64], right[64], *p = left;
	time_t now = time(NULL);
	struct tm tm;
	int n;

	localtime_r(&now, &tm);
	p += sprintf(p, "[orbit] ");
	for (int k = 0; k < V.nsess; k++)
		p += sprintf(p, "%d:%s%s ", k, names[k], V.active == k ? "*" : "-");
	if (V.mon_w)
		sprintf(p, "%d:btop", V.nsess);
	n = strftime(right, sizeof right, "\"zek@orbit\" %H:%M %d-%b-%y", &tm);

	/*
	 * While it moves between the top and the bottom, the bar slides out of
	 * one edge and into the other, so part of it shows at each.
	 */
	for (int k = 0; k < 2; k++) {
		int y = k ? V.h - V.bar + V.top : V.top - V.bar, base = y + 1 + s->font->ascent;

		if (k ? V.top == V.bar : V.top == 0)
			continue;
		XSetForeground(s->dpy, s->gc, V.bar_bg);
		XFillRectangle(s->dpy, V.pm, s->gc, 0, y, V.w, V.bar);
		XSetForeground(s->dpy, s->gc, V.pix[C_ACCENT]);
		XDrawString(s->dpy, V.pm, s->gc, PAD, base, left, strlen(left));
		XSetForeground(s->dpy, s->gc, V.pix[C_TEXT]);
		XDrawString(s->dpy, V.pm, s->gc, V.w - PAD - XTextWidth(s->font, right, n), base, right, n);
		add_rect(r, 0, k ? y : 0, V.w, k ? V.h - y : V.top);
	}
}

void term_init(struct ss *s)
{
	static const char *prompts[] = { "zek@orbit:~$ ", "zek@dsn-gw:~$ " };

	for (int i = 0; i < NCOLORS; i++)
		V.pix[i] = ss_color(s, rgb[i]);
	V.bar_bg = ss_color(s, 0x0c181b);
	V.lh = s->font->ascent + s->font->descent + 1;
	V.cw = XTextWidth(s->font, "M", 1);
	mon_init(s);

	for (int k = 0; k < 2; k++) {
		T = &S[k];
		T->prompt = prompts[k];
		T->dirty = LONG_MAX;
		T->ktime = 2000 + rndf() * 90000;
		T->updays = 1 + rnd() % 40;

		/* Start with a screen that is already full of history. */
		while (T->n < NHIST)
			step();
		T->start = T->frame;
	}
}

static void set_dest(void)
{
	double l = 0;

	for (int i = 0; i < V.npanes; i++) {
		int c = V.order[i];
		double r = i == V.npanes - 1 ? V.w : l + V.frac[i] * V.w;

		V.pane[c].dl = l;
		V.pane[c].dr = r;
		l = r;
	}
}

/*
 * Wide screens get a shell, the monitor and a second shell side by side;
 * narrower ones drop the second shell, then the monitor.
 */
static void split_panes(void)
{
	static const int first[3][3] = { { 0 }, { 0, MON }, { 0, MON, 1 } };
	int n = V.w >= 2400 ? 3 : V.w >= 1400 ? 2 : 1;

	if (n != V.npanes) {
		V.npanes = n;
		V.nsess = n == 3 ? 2 : 1;
		memcpy(V.order, first[n - 1], sizeof V.order);
		for (int i = 0; i < 2; i++)
			V.frac[i] = 1.0 / n;
	}
	memcpy(V.z, V.order, sizeof V.z);
	set_dest();
	for (int i = 0; i < n; i++) {
		int c = V.order[i];

		V.pane[c].l = V.pane[c].dl;
		V.pane[c].r = V.pane[c].dr;
	}
	V.gliding = 0;
	V.mon_w = 0;
	apply_panes();
	if (V.active >= V.nsess)
		V.active = 0;
}

/*
 * Shuffle the panes, give them new widths and move the status bar to the
 * other edge, so nothing stays on the same pixels for long; term_step
 * glides them there.
 */
void term_shuffle(double t)
{
	int n = V.npanes, i, j;
	double d[3];

	for (i = 0; i < n; i++) {
		int c = V.order[i];

		V.pane[c].sl = V.pane[c].l;
		V.pane[c].sr = V.pane[c].r;
	}
	V.top_from = V.top;
	V.bar_up = !V.bar_up;
	V.glide_start = t;
	V.gliding = 1;
	if (n < 2)
		return;
	for (i = n - 1; i > 0; i--) {
		int k = rnd() % (i + 1), tmp = V.order[i];

		V.order[i] = V.order[k];
		V.order[k] = tmp;
	}
	if (n == 2)
		V.frac[0] = 0.42 + rndf() * 0.16;
	else
		do {
			V.frac[0] = 0.26 + rndf() * 0.16;
			V.frac[1] = 0.26 + rndf() * 0.16;
		} while (V.frac[0] + V.frac[1] > 0.74 || V.frac[0] + V.frac[1] < 0.58);
	set_dest();

	for (i = 0; i < n; i++) {
		int c = V.order[i];
		double dist = fabs(V.pane[c].dl - V.pane[c].sl) + fabs(V.pane[c].dr - V.pane[c].sr);

		for (j = i; j > 0 && d[j - 1] > dist; j--) {
			V.z[j] = V.z[j - 1];
			d[j] = d[j - 1];
		}
		V.z[j] = c;
		d[j] = dist;
	}
}

void term_resize(struct ss *s)
{
	Region r = XCreateRegion();

	term_free(s);
	V.w = s->w;
	V.h = s->h;
	V.pm = XCreatePixmap(s->dpy, s->win, V.w, V.h, s->depth);
	V.bar = V.lh + 2;
	V.top = V.bar_up ? V.bar : 0;
	V.rows = (V.h - V.bar - 2 * PAD) / V.lh;
	if (V.rows < 1)
		V.rows = 1;
	if (V.rows > NHIST - 1)
		V.rows = NHIST - 1;
	split_panes();

	draw_panes(s, r);
	draw_bar(s, r);
	V.last = time(NULL);
	XDestroyRegion(r);
}

/* Run one frame of a session and bring its pane up to date. */
static void step_session(struct ss *s, Region r)
{
	long top, from, scroll, i;
	int on, y0;

	step();
	on = T->mode == TYPING && (T->pos > 0 || !(T->frame & 16));
	if (on != T->cursor) {
		T->cursor = on;
		mark(T->n - 1);
	}
	if (T->dirty == LONG_MAX)
		return;

	top = T->n - V.rows;
	scroll = T->n - T->drawn;
	from = T->dirty > top ? T->dirty : top;
	if (scroll > 0 && scroll < V.rows)
		XCopyArea(s->dpy, V.pm, V.pm, s->gc, T->x, V.top + PAD + scroll * V.lh, T->w,
			  (V.rows - scroll) * V.lh, T->x, V.top + PAD);
	for (i = from; i < T->n; i++)
		draw_row(s, i - top, i);

	y0 = scroll > 0 ? PAD : PAD + (from - top) * V.lh;
	add_rect(r, T->x, V.top + y0, T->w, PAD + V.rows * V.lh - y0);
	T->drawn = T->n;
	T->dirty = LONG_MAX;
}

/* One frame of everything in the background; what changed is added to r. */
void term_step(struct ss *s, double t, Region r)
{
	int active = V.active, full = V.gliding;
	time_t now = time(NULL);

	for (int k = 0; k < 2; k++) {
		T = &S[k];
		if (k < V.nsess)
			step_session(s, r);
		else
			step();	/* keep it running, hidden, so it is ready if the screen grows */
	}
	if (V.gliding) {
		double k = (t - V.glide_start) / GLIDE;

		if (k >= 1) {
			k = 1;
			V.gliding = 0;
		}
		k = k < 0 ? 0 : k * k * (3 - 2 * k);
		for (int i = 0; i < V.npanes; i++) {
			int c = V.order[i];

			V.pane[c].l = V.pane[c].sl + (V.pane[c].dl - V.pane[c].sl) * k;
			V.pane[c].r = V.pane[c].sr + (V.pane[c].dr - V.pane[c].sr) * k;
		}
		V.top = V.top_from + ((V.bar_up ? V.bar : 0) - V.top_from) * k + 0.5;
		apply_panes();
		draw_panes(s, r);
		draw_bar(s, r);
	} else if (V.active != active) {
		draw_borders(s, r);
	}
	if (now != V.last) {
		V.last = now;
		if (!full)
			draw_bar(s, r);
		if (V.mon_w && !full) {
			mon_draw(s, V.pm, V.mon_x, V.top, V.mon_w, V.h - V.bar);
			add_rect(r, V.mon_x, V.top, V.mon_w, V.h - V.bar);
		}
	}
}

/* Where the monitor pane's borders are headed; 0 if there is no monitor. */
int term_monitor(int *l, int *r)
{
	if (V.npanes < 2)
		return 0;
	*l = V.pane[MON].dl + 0.5;
	*r = V.pane[MON].dr + 0.5;
	return 1;
}

Pixmap term_pixmap(void)
{
	return V.pm;
}

void term_free(struct ss *s)
{
	if (V.pm)
		XFreePixmap(s->dpy, V.pm);
	V.pm = 0;
}
