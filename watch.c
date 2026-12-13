#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <X11/Xlib.h>
#include "ss.h"

#define INFO_LINES 4
#define FULL (360 * 64)

static struct {
	unsigned long bg, strap, ridge, button, button_hi, cas, bevel, screw, slot;
	unsigned long bezel, bezel_ring, bezel_text, north, dial, dial_ring, tick, lume, print;
	unsigned long sub, sub_ring, needle_s, lcd, lcd_ring, lcd_text, hand, second, text, rule;
	long last;
	int cx, cy, tb;
	double rc, rd;
} W;

static XPoint polar(double cx, double cy, double r, double deg)
{
	return (XPoint){ cx + r * sin(deg * DEG) + 0.5, cy - r * cos(deg * DEG) + 0.5 };
}

static void disc(struct ss *s, Drawable d, double x, double y, double r)
{
	XFillArc(s->dpy, d, s->gc, x - r, y - r, 2 * r, 2 * r, 0, FULL);
}

static void ring(struct ss *s, Drawable d, double x, double y, double r)
{
	XDrawArc(s->dpy, d, s->gc, x - r, y - r, 2 * r, 2 * r, 0, FULL);
}

static void width(struct ss *s, int w)
{
	XSetLineAttributes(s->dpy, s->gc, w, LineSolid, CapButt, JoinMiter);
}

static void ray(struct ss *s, Drawable d, double r0, double r1, double deg)
{
	XPoint a = polar(W.cx, W.cy, r0, deg), b = polar(W.cx, W.cy, r1, deg);

	XDrawLine(s->dpy, d, s->gc, a.x, a.y, b.x, b.y);
}

static void text_at(struct ss *s, Drawable d, XFontStruct *f, int x, int y, const char *str)
{
	int n = strlen(str);

	XSetFont(s->dpy, s->gc, f->fid);
	XDrawString(s->dpy, d, s->gc, x - XTextWidth(f, str, n) / 2,
		    y + (f->ascent - f->descent) / 2, str, n);
	XSetFont(s->dpy, s->gc, s->font->fid);
}

/* A sword hand: tapered tail, widest near the tip, then a point. */
static void hand(struct ss *s, Drawable d, double deg, double len, double w)
{
	double c = cos(deg * DEG), sn = sin(deg * DEG);
	double pts[5][2] = {
		{ -0.12 * len, -0.3 * w }, { 0.72 * len, -0.5 * w }, { len, 0 },
		{ 0.72 * len, 0.5 * w }, { -0.12 * len, 0.3 * w },
	};
	XPoint p[5];

	for (int i = 0; i < 5; i++)
		p[i] = (XPoint){ W.cx + pts[i][0] * sn + pts[i][1] * c + 0.5,
				 W.cy - pts[i][0] * c + pts[i][1] * sn + 0.5 };
	XSetForeground(s->dpy, s->gc, W.hand);
	XFillPolygon(s->dpy, d, s->gc, p, 5, Convex, CoordModeOrigin);
	XSetForeground(s->dpy, s->gc, W.lume);
	width(s, w > 6 ? 2 : 1);
	ray(s, d, 0.25 * len, 0.68 * len, deg);
	width(s, 0);
}

void watch_init(struct ss *s)
{
	W.bg = ss_color(s, 0x04090b);
	W.strap = ss_color(s, 0x0a1316);
	W.ridge = ss_color(s, 0x12252b);
	W.button = ss_color(s, 0x1d3a42);
	W.button_hi = ss_color(s, 0x3f7480);
	W.cas = ss_color(s, 0x0d1a1d);
	W.bevel = ss_color(s, 0x1d3a42);
	W.screw = ss_color(s, 0x2b4d55);
	W.slot = ss_color(s, 0x0a1316);
	W.bezel = ss_color(s, 0x081215);
	W.bezel_ring = ss_color(s, 0x1d3a42);
	W.bezel_text = ss_color(s, 0x4f8f9b);
	W.north = ss_color(s, 0xd9a650);
	W.dial = ss_color(s, 0x050b0d);
	W.dial_ring = ss_color(s, 0x12262b);
	W.tick = ss_color(s, 0x3d6670);
	W.lume = ss_color(s, 0x00e5ff);
	W.print = ss_color(s, 0xbcefff);
	W.sub = ss_color(s, 0x0a1619);
	W.sub_ring = ss_color(s, 0x1d5866);
	W.needle_s = ss_color(s, 0x4d7680);
	W.lcd = ss_color(s, 0x0b2226);
	W.lcd_ring = ss_color(s, 0x1d5866);
	W.lcd_text = ss_color(s, 0x7fe9f7);
	W.hand = ss_color(s, 0xd8f9ff);
	W.second = ss_color(s, 0xd9a650);
	W.text = ss_color(s, 0x7fb3bd);
	W.rule = ss_color(s, 0x1d3a42);
	W.last = -1;
}

int watch_height(struct ss *s, int w)
{
	return wm_title_h(s) + w + INFO_LINES * wm_line_h(s) + 10;
}

void watch_resize(struct ss *s, struct panel *p, int w)
{
	watch_free(s, p);
	p->w = w;
	p->h = watch_height(s, w);
	p->pm = XCreatePixmap(s->dpy, s->win, p->w, p->h, s->depth);
	W.tb = wm_title_h(s);
	W.cx = w / 2;
	W.cy = W.tb + w / 2;
	W.rc = w * 0.40;
	W.rd = W.rc * 0.66;
	W.last = -1;
}

static void draw_case(struct ss *s, Drawable d, int w)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;
	XPoint oct[8], in[8];
	double rv = W.rc / cos(22.5 * DEG);
	int sw = w * 0.27;

	XSetForeground(dpy, gc, W.strap);
	XFillRectangle(dpy, d, gc, W.cx - sw, W.tb, 2 * sw, w);
	XSetForeground(dpy, gc, W.ridge);
	for (int y = W.tb + 3; y < W.tb + w; y += 6)
		XFillRectangle(dpy, d, gc, W.cx - sw, y, 2 * sw, 2);

	for (int i = 0; i < 4; i++) {
		XPoint b = polar(W.cx, W.cy, W.rc * 1.03, 60 + 60 * i + (i > 1) * 60);
		int bw = w * 0.08, bh = w * 0.05;

		XSetForeground(dpy, gc, W.button);
		XFillRectangle(dpy, d, gc, b.x - bw / 2, b.y - bh / 2, bw, bh);
		XSetForeground(dpy, gc, W.button_hi);
		XFillRectangle(dpy, d, gc, b.x - bw / 2, b.y - bh / 2, bw, 1);
	}

	for (int i = 0; i < 8; i++) {
		oct[i] = polar(W.cx, W.cy, rv, 22.5 + 45 * i);
		in[i] = polar(W.cx, W.cy, rv * 0.93, 22.5 + 45 * i);
	}
	XSetForeground(dpy, gc, W.cas);
	XFillPolygon(dpy, d, gc, oct, 8, Convex, CoordModeOrigin);
	XSetForeground(dpy, gc, W.bevel);
	width(s, 2);
	XDrawLines(dpy, d, gc, oct, 8, CoordModeOrigin);
	XDrawLine(dpy, d, gc, oct[7].x, oct[7].y, oct[0].x, oct[0].y);
	width(s, 0);
	XDrawLines(dpy, d, gc, in, 8, CoordModeOrigin);
	XDrawLine(dpy, d, gc, in[7].x, in[7].y, in[0].x, in[0].y);

	for (int i = 0; i < 4; i++) {
		XPoint c = polar(W.cx, W.cy, W.rc * 0.9, 45 + 90 * i);
		double r = w * 0.022 + 1;
		XPoint a = polar(c.x, c.y, r * 0.8, 30 + 90 * i), b = polar(c.x, c.y, r * 0.8, 210 + 90 * i);

		XSetForeground(dpy, gc, W.screw);
		disc(s, d, c.x, c.y, r);
		XSetForeground(dpy, gc, W.slot);
		XDrawLine(dpy, d, gc, a.x, a.y, b.x, b.y);
	}
}

static void draw_bezel(struct ss *s, Drawable d)
{
	static const char *cardinal[] = { "N", "E", "S", "W" };
	double rb = W.rc * 0.80, mid = (rb + W.rd) / 2;

	XSetForeground(s->dpy, s->gc, W.bezel);
	disc(s, d, W.cx, W.cy, rb);
	XSetForeground(s->dpy, s->gc, W.bezel_ring);
	width(s, 2);
	ring(s, d, W.cx, W.cy, rb);
	width(s, 0);
	for (int i = 0; i < 12; i++) {
		XPoint p = polar(W.cx, W.cy, mid, i * 30);

		if (i % 3 == 0) {
			XSetForeground(s->dpy, s->gc, i ? W.bezel_text : W.north);
			text_at(s, d, s->small, p.x, p.y, cardinal[i / 3]);
		} else {
			XSetForeground(s->dpy, s->gc, W.bezel_text);
			XFillRectangle(s->dpy, d, s->gc, p.x - 1, p.y - 1, 2, 2);
		}
	}
}

static void draw_dial(struct ss *s, Drawable d)
{
	XSetForeground(s->dpy, s->gc, W.dial);
	disc(s, d, W.cx, W.cy, W.rd);
	XSetForeground(s->dpy, s->gc, W.dial_ring);
	ring(s, d, W.cx, W.cy, W.rd);

	XSetForeground(s->dpy, s->gc, W.tick);
	for (int i = 0; i < 60; i++)
		if (i % 5)
			ray(s, d, W.rd * 0.91, W.rd * 0.97, i * 6);
	XSetForeground(s->dpy, s->gc, W.lume);
	width(s, 3);
	for (int i = 0; i < 12; i++) {
		if (i == 0) {
			ray(s, d, W.rd * 0.76, W.rd * 0.96, -3.5);
			ray(s, d, W.rd * 0.76, W.rd * 0.96, 3.5);
		} else {
			ray(s, d, W.rd * 0.80, W.rd * 0.96, i * 30);
		}
	}
	width(s, 0);

	XSetForeground(s->dpy, s->gc, W.print);
	text_at(s, d, s->bold, W.cx, W.cy - W.rd * 0.52, "ZEK-SS");
	XSetForeground(s->dpy, s->gc, W.bezel_text);
	text_at(s, d, s->small, W.cx, W.cy - W.rd * 0.36, "x86_64");
}

static void draw_subdials(struct ss *s, Drawable d, const struct tm *utc, double heading)
{
	double r = W.rd * 0.22, lx = W.cx - W.rd * 0.44, rx = W.cx + W.rd * 0.44;
	double north = -heading;
	XPoint tip, tail, l, rr;
	char buf[16];

	XSetForeground(s->dpy, s->gc, W.sub);
	disc(s, d, lx, W.cy, r);
	disc(s, d, rx, W.cy, r);
	XSetForeground(s->dpy, s->gc, W.sub_ring);
	ring(s, d, lx, W.cy, r);
	ring(s, d, rx, W.cy, r);

	/* Compass: amber half points north. */
	tip = polar(lx, W.cy, r * 0.85, north);
	tail = polar(lx, W.cy, r * 0.85, north + 180);
	l = polar(lx, W.cy, r * 0.16, north - 90);
	rr = polar(lx, W.cy, r * 0.16, north + 90);
	XSetForeground(s->dpy, s->gc, W.north);
	XFillPolygon(s->dpy, d, s->gc, (XPoint[]){ tip, l, rr }, 3, Convex, CoordModeOrigin);
	XSetForeground(s->dpy, s->gc, W.needle_s);
	XFillPolygon(s->dpy, d, s->gc, (XPoint[]){ tail, l, rr }, 3, Convex, CoordModeOrigin);
	snprintf(buf, sizeof buf, "HDG %03d", (int)(heading + 360.5) % 360);
	XSetForeground(s->dpy, s->gc, W.bezel_text);
	text_at(s, d, s->small, lx, W.cy + r + s->small->ascent + 1, buf);

	/* Second time zone on a 24 hour scale. */
	XSetForeground(s->dpy, s->gc, W.tick);
	for (int i = 0; i < 24; i++) {
		XPoint a = polar(rx, W.cy, r * (i % 6 ? 0.85 : 0.7), i * 15);
		XPoint b = polar(rx, W.cy, r * 0.95, i * 15);

		XDrawLine(s->dpy, d, s->gc, a.x, a.y, b.x, b.y);
	}
	tip = polar(rx, W.cy, r * 0.8, (utc->tm_hour + utc->tm_min / 60.0) * 15);
	XSetForeground(s->dpy, s->gc, W.lume);
	width(s, 2);
	XDrawLine(s->dpy, d, s->gc, rx, W.cy, tip.x, tip.y);
	width(s, 0);
	XSetForeground(s->dpy, s->gc, W.bezel_text);
	text_at(s, d, s->small, rx, W.cy + r + s->small->ascent + 1, "UTC");
}

static void draw_lcd(struct ss *s, Drawable d, const struct tm *tm)
{
	char date[16], clock[16];
	XFontStruct *big = s->bold;
	int lw = W.rd * 0.86, top = W.cy + W.rd * 0.36, lh;

	strftime(date, sizeof date, "%a %m-%d", tm);
	for (char *c = date; *c; c++)
		*c = *c >= 'a' && *c <= 'z' ? *c - 32 : *c;
	strftime(clock, sizeof clock, "%H:%M:%S", tm);
	if (XTextWidth(big, clock, 8) > lw - 4)
		big = s->small;
	lh = s->small->ascent + s->small->descent + big->ascent + big->descent + 6;

	XSetForeground(s->dpy, s->gc, W.lcd);
	XFillRectangle(s->dpy, d, s->gc, W.cx - lw / 2, top, lw, lh);
	XSetForeground(s->dpy, s->gc, W.lcd_ring);
	XDrawRectangle(s->dpy, d, s->gc, W.cx - lw / 2, top, lw, lh);
	XSetForeground(s->dpy, s->gc, W.lcd_text);
	text_at(s, d, s->small, W.cx, top + 2 + (s->small->ascent + s->small->descent) / 2, date);
	text_at(s, d, big, W.cx,
		top + 4 + s->small->ascent + s->small->descent + (big->ascent + big->descent) / 2,
		clock);
}

static void draw_info(struct ss *s, struct panel *p, time_t now, const struct tm *tm)
{
	char l[INFO_LINES][96], tz[8];
	int up = host.uptime, y = W.tb + p->w, lh = wm_line_h(s);

	strftime(tz, sizeof tz, "%z", tm);
	snprintf(l[0], sizeof l[0], "up %dd %02d:%02d  load %.2f %.2f",
		 up / 86400, up / 3600 % 24, up / 60 % 60, host.load[0], host.load[1]);
	snprintf(l[1], sizeof l[1], "mem %.1f/%.1fG  procs %d/%d",
		 host.mem_used, host.mem_total, host.running, host.procs);
	if (host.temp > 0)
		snprintf(l[2], sizeof l[2], "%s %.1f\xb0" "C  %s", host.temp_label, host.temp, host.kernel);
	else
		snprintf(l[2], sizeof l[2], "%s", host.kernel);
	snprintf(l[3], sizeof l[3], "unix %ld  UTC%s", (long)now, tz);

	XSetForeground(s->dpy, s->gc, W.rule);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, y, p->w, 1);
	XSetForeground(s->dpy, s->gc, W.text);
	for (int i = 0; i < INFO_LINES; i++)
		XDrawString(s->dpy, p->pm, s->gc, 10, y + 5 + s->font->ascent + i * lh,
			    l[i], strlen(l[i]));
}

/* Redraws once a second, or when forced; returns 1 if the pixmap changed. */
int watch_draw(struct ss *s, struct panel *p, int force)
{
	time_t now = time(NULL);
	struct tm tm, utc;
	double heading, t = now;
	char right[16];

	if (now == W.last && !force)
		return 0;
	W.last = now;
	localtime_r(&now, &tm);
	gmtime_r(&now, &utc);
	heading = 40 + 25 * sin(t / 37) + 6 * sin(t / 9);

	XSetForeground(s->dpy, s->gc, W.bg);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, 0, p->w, p->h);
	draw_case(s, p->pm, p->w);
	draw_bezel(s, p->pm);
	draw_dial(s, p->pm);
	draw_subdials(s, p->pm, &utc, heading);
	draw_lcd(s, p->pm, &tm);

	hand(s, p->pm, (tm.tm_hour % 12 + tm.tm_min / 60.0) * 30, W.rd * 0.55, W.rd * 0.11);
	hand(s, p->pm, (tm.tm_min + tm.tm_sec / 60.0) * 6, W.rd * 0.86, W.rd * 0.08);
	XSetForeground(s->dpy, s->gc, W.second);
	width(s, 2);
	ray(s, p->pm, -W.rd * 0.2, W.rd * 0.93, tm.tm_sec * 6);
	width(s, 0);
	{
		XPoint cw = polar(W.cx, W.cy, -W.rd * 0.14, tm.tm_sec * 6);

		disc(s, p->pm, cw.x, cw.y, W.rd * 0.045 + 1);
	}
	XSetForeground(s->dpy, s->gc, W.hand);
	disc(s, p->pm, W.cx, W.cy, W.rd * 0.05 + 2);
	XSetForeground(s->dpy, s->gc, W.dial);
	disc(s, p->pm, W.cx, W.cy, 1.5);

	draw_info(s, p, now, &tm);
	strftime(right, sizeof right, "%Z", &tm);
	wm_frame(s, p, "clock: local", right);
	return 1;
}

void watch_free(struct ss *s, struct panel *p)
{
	if (p->pm)
		XFreePixmap(s->dpy, p->pm);
	p->pm = 0;
}
