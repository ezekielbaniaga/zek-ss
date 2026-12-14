/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include "ss.h"

/*
 * A system monitor in the style of btop, drawn into one tmux pane of the
 * background once a second. Every number on it is read from /proc.
 */

#define MAXCPU 64
#define NHIST 600		/* seconds of history kept for the graphs */
#define NRAMP 16
#define MAXPROC 64
#define HASH 8192		/* open addressing table of per-process cpu time */
#define PROC_EVERY 2		/* seconds between scans of /proc/<pid> */

enum { G_CPU, G_RX, G_TX, G_RD, G_WR, NGRAPH };

struct proc {
	int pid, threads;
	double cpu, mem;	/* percent, MiB */
	char name[16];
};

struct slot {
	int pid;
	unsigned long long ticks;
};

static struct {
	unsigned long bg, box, title, text, dim, bright, warn, ramp[NRAMP];
	int ncpu;
	unsigned long long busy[MAXCPU + 1], total[MAXCPU + 1];
	double load[MAXCPU + 1];	/* 0..1, index 0 is all cores */
	unsigned long long rx, tx, rd, wr;
	double rate[NGRAPH];		/* bytes per second, or load for G_CPU */
	float hist[NGRAPH][NHIST];
	int head, samples;
	double mem_total, mem_avail, mem_cache, swap_total, swap_free;	/* MiB */

	struct proc top[MAXPROC];
	int ntop, nprocs, nthreads;
	struct slot tab[2][HASH];
	int cur;
	long tck, page;
	double scanned;
	time_t sampled;
} M;

static double now_mono(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

void mon_init(struct ss *s)
{
	M.bg = ss_color(s, 0x070d0f);
	M.box = ss_color(s, 0x1d3a42);
	M.title = ss_color(s, 0x00e5ff);
	M.text = ss_color(s, 0x5a8790);
	M.dim = ss_color(s, 0x2c4a51);
	M.bright = ss_color(s, 0xbcefff);
	M.warn = ss_color(s, 0xd9a650);
	/* Teal for idle, cyan for busy, amber when it is working hard. */
	for (int i = 0; i < NRAMP; i++) {
		double t = i / (NRAMP - 1.0);

		M.ramp[i] = t < 0.6 ? ss_mix(s, 0x0d4a55, 0x00e5ff, t / 0.6)
				    : ss_mix(s, 0x00e5ff, 0xd9a650, (t - 0.6) / 0.4);
	}
	M.tck = sysconf(_SC_CLK_TCK);
	M.page = sysconf(_SC_PAGESIZE);
	if (M.tck <= 0)
		M.tck = 100;
	if (M.page <= 0)
		M.page = 4096;
}

static void read_cpu(void)
{
	FILE *f = fopen("/proc/stat", "r");
	char line[256];

	if (!f)
		return;
	M.ncpu = 0;
	while (fgets(line, sizeof line, f) && !strncmp(line, "cpu", 3)) {
		unsigned long long v[8] = { 0 }, busy, total = 0;
		int k = isdigit((unsigned char)line[3]) ? atoi(line + 3) + 1 : 0;

		if (k > MAXCPU)
			continue;
		sscanf(line + 3 + strcspn(line + 3, " "), "%llu %llu %llu %llu %llu %llu %llu %llu",
		       &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]);
		for (int i = 0; i < 8; i++)
			total += v[i];
		busy = total - v[3] - v[4];
		if (M.total[k] && total > M.total[k])
			M.load[k] = (double)(busy - M.busy[k]) / (total - M.total[k]);
		M.busy[k] = busy;
		M.total[k] = total;
		if (k > M.ncpu)
			M.ncpu = k;
	}
	fclose(f);
}

static void read_mem(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char key[32];
	double kb, buffers = 0, cached = 0;

	if (!f)
		return;
	while (fscanf(f, "%31s %lf kB", key, &kb) == 2) {
		if (!strcmp(key, "MemTotal:"))
			M.mem_total = kb / 1024;
		else if (!strcmp(key, "MemAvailable:"))
			M.mem_avail = kb / 1024;
		else if (!strcmp(key, "Buffers:"))
			buffers = kb / 1024;
		else if (!strcmp(key, "Cached:"))
			cached = kb / 1024;
		else if (!strcmp(key, "SwapTotal:"))
			M.swap_total = kb / 1024;
		else if (!strcmp(key, "SwapFree:"))
			M.swap_free = kb / 1024;
	}
	M.mem_cache = buffers + cached;
	fclose(f);
}

/* Change in a counter since the last second, or 0 on the first reading. */
static double delta(unsigned long long *last, unsigned long long v)
{
	double d = *last && v >= *last ? v - *last : 0;

	*last = v;
	return d;
}

static void read_net(void)
{
	FILE *f = fopen("/proc/net/dev", "r");
	char line[512];
	unsigned long long rx = 0, tx = 0;

	if (!f)
		return;
	while (fgets(line, sizeof line, f)) {
		char *colon = strchr(line, ':'), *name = line;
		unsigned long long v[9];

		if (!colon)
			continue;
		*colon = '\0';
		while (*name == ' ')
			name++;
		if (!strcmp(name, "lo"))
			continue;
		if (sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu",
			   &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) == 9) {
			rx += v[0];
			tx += v[8];
		}
	}
	fclose(f);
	M.rate[G_RX] = delta(&M.rx, rx);
	M.rate[G_TX] = delta(&M.tx, tx);
}

/* Whole disks only, so partitions are not counted twice. */
static int is_disk(const char *n)
{
	size_t len = strlen(n);

	if (!strncmp(n, "nvme", 4) || !strncmp(n, "mmcblk", 6))
		return !strchr(n + 4, 'p');
	if (!strncmp(n, "sd", 2) || !strncmp(n, "vd", 2))
		return len > 2 && isalpha((unsigned char)n[len - 1]);
	return 0;
}

static void read_disk(void)
{
	FILE *f = fopen("/proc/diskstats", "r");
	char line[256], name[32];
	unsigned long long rd = 0, wr = 0, r, w, skip;

	if (!f)
		return;
	while (fgets(line, sizeof line, f))
		if (sscanf(line, "%*u %*u %31s %llu %llu %llu %llu %llu %llu %llu",
			   name, &skip, &skip, &r, &skip, &skip, &skip, &w) == 8 && is_disk(name)) {
			rd += r * 512;
			wr += w * 512;
		}
	fclose(f);
	M.rate[G_RD] = delta(&M.rd, rd);
	M.rate[G_WR] = delta(&M.wr, wr);
}

static struct slot *find(struct slot *tab, int pid, int add)
{
	unsigned int h = (unsigned int)pid * 2654435761u % HASH;

	for (int n = 0; n < HASH; n++, h = (h + 1) % HASH) {
		if (tab[h].pid == pid)
			return &tab[h];
		if (!tab[h].pid) {
			if (!add)
				return NULL;
			tab[h].pid = pid;
			return &tab[h];
		}
	}
	return NULL;
}

/* The busiest processes since the last scan, kept sorted by cpu. */
static void read_procs(void)
{
	struct slot *old = M.tab[M.cur], *new = M.tab[!M.cur];
	double t = now_mono(), dt = t - M.scanned;
	DIR *dir = opendir("/proc");
	struct dirent *e;

	if (!dir)
		return;
	memset(new, 0, sizeof M.tab[0]);
	M.ntop = M.nprocs = M.nthreads = 0;
	while ((e = readdir(dir))) {
		char path[64], buf[512], *p;
		unsigned long long ut, st;
		long threads, rss;
		struct slot *was, *now;
		struct proc pr;
		int pid = atoi(e->d_name), n, k;
		FILE *f;

		if (pid <= 0)
			continue;
		snprintf(path, sizeof path, "/proc/%d/stat", pid);
		if (!(f = fopen(path, "r")))
			continue;
		n = fread(buf, 1, sizeof buf - 1, f);
		fclose(f);
		buf[n > 0 ? n : 0] = '\0';
		if (!(p = strrchr(buf, ')')))
			continue;
		/* Fields after the name, from state (3) on: utime is 14, rss is 24. */
		if (sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu "
			   "%*d %*d %*d %*d %ld %*d %*u %*u %ld", &ut, &st, &threads, &rss) != 4)
			continue;
		M.nprocs++;
		M.nthreads += threads;
		if ((now = find(new, pid, 1)))
			now->ticks = ut + st;
		was = find(old, pid, 0);
		if (!was || M.scanned == 0 || dt <= 0)
			continue;

		pr.pid = pid;
		pr.threads = threads;
		pr.cpu = (ut + st - was->ticks) * 100.0 / (M.tck * dt);
		pr.mem = rss * (double)M.page / (1 << 20);
		n = p - strchr(buf, '(') - 1;
		if (n > (int)sizeof pr.name - 1)
			n = sizeof pr.name - 1;
		memcpy(pr.name, strchr(buf, '(') + 1, n > 0 ? n : 0);
		pr.name[n > 0 ? n : 0] = '\0';

		for (k = M.ntop; k > 0 && (M.top[k - 1].cpu < pr.cpu ||
			(M.top[k - 1].cpu == pr.cpu && M.top[k - 1].mem < pr.mem)); k--)
			if (k < MAXPROC)
				M.top[k] = M.top[k - 1];
		if (k < MAXPROC) {
			M.top[k] = pr;
			if (M.ntop < MAXPROC)
				M.ntop++;
		}
	}
	closedir(dir);
	M.cur = !M.cur;
	M.scanned = t;
}

static void sample(void)
{
	time_t now = time(NULL);

	if (now == M.sampled)
		return;
	read_cpu();
	read_mem();
	read_net();
	read_disk();
	if (M.scanned == 0 || now % PROC_EVERY == 0)
		read_procs();
	M.rate[G_CPU] = M.load[0];
	M.head = (M.head + 1) % NHIST;
	for (int g = 0; g < NGRAPH; g++)
		M.hist[g][M.head] = M.rate[g];
	if (M.samples < NHIST)
		M.samples++;
	M.sampled = now;
}

static void fg(struct ss *s, unsigned long c)
{
	XSetForeground(s->dpy, s->gc, c);
}

static void str(struct ss *s, Drawable d, int x, int y, const char *t)
{
	XDrawString(s->dpy, d, s->gc, x, y + s->font->ascent, t, strlen(t));
}

static unsigned long heat(double v)
{
	int i = v * (NRAMP - 1) + 0.5;

	return M.ramp[i < 0 ? 0 : i >= NRAMP ? NRAMP - 1 : i];
}

/* A box with its title set into the top border, like btop. */
static void box(struct ss *s, Drawable d, int x, int y, int w, int h, const char *title,
		const char *note)
{
	int cw = XTextWidth(s->font, "M", 1), lh = s->font->ascent + s->font->descent;
	int n = strlen(title);

	fg(s, M.box);
	XDrawRectangle(s->dpy, d, s->gc, x, y + lh / 2, w - 1, h - lh / 2 - 1);
	fg(s, M.bg);
	XFillRectangle(s->dpy, d, s->gc, x + cw, y, (n + 2) * cw, lh);
	fg(s, M.title);
	str(s, d, x + 2 * cw, y, title);
	if (note) {
		n = strlen(note);
		fg(s, M.bg);
		XFillRectangle(s->dpy, d, s->gc, x + w - (n + 3) * cw, y, (n + 2) * cw, lh);
		fg(s, M.text);
		str(s, d, x + w - (n + 2) * cw, y, note);
	}
}

/* Newest sample on the right; bars grow up, or down from the top if flip. */
static void graph(struct ss *s, Drawable d, int g, int x, int y, int w, int h, double scale,
		  int flip)
{
	int step = 3;

	for (int i = 0, px = x + w - step; i < M.samples && px >= x; i++, px -= step) {
		double v = M.hist[g][(M.head - i + NHIST) % NHIST] / scale;
		int bh = (v > 1 ? 1 : v) * h + 0.5;

		if (bh <= 0)
			continue;
		fg(s, heat(v));
		XFillRectangle(s->dpy, d, s->gc, px, flip ? y : y + h - bh, step - 1, bh);
	}
}

static void meter(struct ss *s, Drawable d, int x, int y, int w, int h, double v)
{
	v = v < 0 ? 0 : v > 1 ? 1 : v;
	fg(s, M.dim);
	for (int px = x; px < x + w; px += 3)
		XFillRectangle(s->dpy, d, s->gc, px, y, 2, h);
	for (int px = x; px < x + w * v; px += 3) {
		fg(s, heat((double)(px - x) / w));
		XFillRectangle(s->dpy, d, s->gc, px, y, 2, h);
	}
}

static void human(char *buf, int n, double bytes)
{
	static const char *unit[] = { "B", "KiB", "MiB", "GiB" };
	int u = 0;

	while (bytes >= 1024 && u < 3) {
		bytes /= 1024;
		u++;
	}
	snprintf(buf, n, u ? "%.1f %s" : "%.0f %s", bytes, unit[u]);
}

static double peak(int g, double floor)
{
	double m = floor;

	for (int i = 0; i < M.samples; i++)
		if (M.hist[g][i] > m)
			m = M.hist[g][i];
	return m;
}

static void draw_cpu(struct ss *s, Drawable d, int x, int y, int w, int h)
{
	int cw = XTextWidth(s->font, "M", 1), lh = s->font->ascent + s->font->descent + 1;
	int list = 26 * cw, gx = x + cw, gw = w - list - 3 * cw, top = y + lh + 2;
	int rows = (h - lh - 8) / lh, ly = top;
	char buf[64];

	snprintf(buf, sizeof buf, "%d cores", M.ncpu);
	box(s, d, x, y, w, h, "cpu", buf);
	graph(s, d, G_CPU, gx, top, gw, h - lh - 8, 1, 0);

	for (int k = 1; k <= M.ncpu && ly + lh <= y + h - 2 * lh; k++, ly += lh) {
		snprintf(buf, sizeof buf, "C%-2d", k - 1);
		fg(s, M.text);
		str(s, d, x + w - list, ly, buf);
		meter(s, d, x + w - list + 4 * cw, ly + 3, 14 * cw, lh - 6, M.load[k]);
		snprintf(buf, sizeof buf, "%3.0f%%", M.load[k] * 100);
		fg(s, M.load[k] > 0.85 ? M.warn : M.bright);
		str(s, d, x + w - list + 19 * cw, ly, buf);
	}
	if (rows > 2) {
		ly = y + h - 2 * lh - 2;
		snprintf(buf, sizeof buf, "load %.2f %.2f %.2f", host.load[0], host.load[1], host.load[2]);
		fg(s, M.text);
		str(s, d, x + w - list, ly, buf);
		if (host.temp > 0) {
			snprintf(buf, sizeof buf, "%s %.1f\xb0" "C  all %3.0f%%", host.temp_label,
				 host.temp, M.load[0] * 100);
			fg(s, host.temp > 85 ? M.warn : M.text);
			str(s, d, x + w - list, ly + lh, buf);
		}
	}
}

static void draw_mem(struct ss *s, Drawable d, int x, int y, int w, int h)
{
	int cw = XTextWidth(s->font, "M", 1), lh = s->font->ascent + s->font->descent + 1;
	double used = M.mem_total - M.mem_avail, swap = M.swap_total - M.swap_free;
	struct {
		const char *name;
		double v, of;
	} rows[] = {
		{ "used", used, M.mem_total }, { "cache", M.mem_cache, M.mem_total },
		{ "avail", M.mem_avail, M.mem_total }, { "swap", swap, M.swap_total },
	};
	char buf[64], total[16];
	int ly = y + lh + 4;

	human(total, sizeof total, M.mem_total * (1 << 20));
	box(s, d, x, y, w, h, "mem", total);
	for (int i = 0; i < 4 && ly + 2 * lh <= y + h; i++, ly += 2 * lh) {
		human(total, sizeof total, rows[i].v * (1 << 20));
		snprintf(buf, sizeof buf, "%-6s%10s", rows[i].name, total);
		fg(s, M.text);
		str(s, d, x + cw, ly, buf);
		meter(s, d, x + cw, ly + lh, w - 2 * cw, lh / 2, rows[i].of > 0 ? rows[i].v / rows[i].of : 0);
	}
}

/* Two counters, one above the axis and one hanging below it. */
static void draw_pair(struct ss *s, Drawable d, int x, int y, int w, int h, const char *title,
		      int up, int down, const char *lu, const char *ld)
{
	int cw = XTextWidth(s->font, "M", 1), lh = s->font->ascent + s->font->descent + 1;
	int gy = y + lh + 2, gh = (h - 3 * lh - 6) / 2;
	double scale = peak(up, 1024) > peak(down, 1024) ? peak(up, 1024) : peak(down, 1024);
	char a[16], b[16], buf[64];

	human(a, sizeof a, scale);
	snprintf(buf, sizeof buf, "peak %s/s", a);
	box(s, d, x, y, w, h, title, buf);
	if (gh < 4)
		return;
	graph(s, d, up, x + cw, gy, w - 2 * cw, gh, scale, 0);
	graph(s, d, down, x + cw, gy + gh + 1, w - 2 * cw, gh, scale, 1);
	fg(s, M.dim);
	XFillRectangle(s->dpy, d, s->gc, x + cw, gy + gh, w - 2 * cw, 1);
	human(a, sizeof a, M.rate[up]);
	human(b, sizeof b, M.rate[down]);
	snprintf(buf, sizeof buf, "%s %s/s", lu, a);
	fg(s, M.bright);
	str(s, d, x + cw, y + h - 2 * lh, buf);
	snprintf(buf, sizeof buf, "%s %s/s", ld, b);
	fg(s, M.text);
	str(s, d, x + w / 2, y + h - 2 * lh, buf);
}

static void draw_procs(struct ss *s, Drawable d, int x, int y, int w, int h)
{
	int cw = XTextWidth(s->font, "M", 1), lh = s->font->ascent + s->font->descent + 1;
	int ly = y + lh + 2, bar = w - 52 * cw > 24 * cw ? 24 * cw : w - 52 * cw;
	char buf[96];

	snprintf(buf, sizeof buf, "%d tasks, %d threads", M.nprocs, M.nthreads);
	box(s, d, x, y, w, h, "proc", buf);
	fg(s, M.dim);
	str(s, d, x + cw, ly, "    PID  PROGRAM           THR      MEM    CPU%");
	ly += lh;
	for (int i = 0; i < M.ntop && ly + lh <= y + h - 4; i++, ly += lh) {
		const struct proc *p = &M.top[i];

		snprintf(buf, sizeof buf, "%7d  %-16s %4d %6.0fM  %6.1f", p->pid, p->name,
			 p->threads, p->mem, p->cpu);
		fg(s, i == 0 ? M.bright : M.text);
		str(s, d, x + cw, ly, buf);
		if (bar > 4 * cw)
			meter(s, d, x + 50 * cw, ly + lh / 3, bar, lh / 3, p->cpu / 100);
	}
}

/* Sample /proc if a second has passed, then draw the whole pane. */
void mon_draw(struct ss *s, Drawable d, int x, int y, int w, int h)
{
	int lh = s->font->ascent + s->font->descent + 1, pad = 4, gap = 6, third;
	int ch, mh, bottom = y + h - pad;

	sample();
	fg(s, M.bg);
	XFillRectangle(s->dpy, d, s->gc, x, y, w, h);
	x += pad;
	y += pad;
	w -= 2 * pad;
	h -= 2 * pad;

	ch = (M.ncpu > 6 ? M.ncpu : 6) * lh + 4 * lh;
	if (ch > h / 3)
		ch = h / 3;
	mh = 11 * lh;
	third = (w - 2 * gap) / 3;
	draw_cpu(s, d, x, y, w, ch);
	y += ch + gap;
	draw_mem(s, d, x, y, third, mh);
	draw_pair(s, d, x + third + gap, y, third, mh, "disk", G_RD, G_WR, "read", "write");
	draw_pair(s, d, x + 2 * (third + gap), y, w - 2 * (third + gap), mh, "net", G_RX, G_TX,
		  "rx", "tx");
	y += mh + gap;
	if (bottom - y > 4 * lh)
		draw_procs(s, d, x, y, w, bottom - y);
}
