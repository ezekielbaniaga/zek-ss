/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <X11/Xlib.h>
#include "ss.h"

#define INFO_LINES 4
#define FULL (360 * 64)
#define NSHADE 16
#define LIGHT 315		/* light comes from the top left */

static struct {
	unsigned long bg, strap, strap_hi, strap_lo, shadow;
	unsigned long bezel, bezel_text, north, rehaut, dial, dial_tex, glare, tick, lume, print;
	unsigned long sub, sub_tex, sub_ring, needle_s, lcd, lcd_ghost, lcd_text, second, text, rule;
	unsigned long metal[NSHADE], steel[NSHADE];
	Pixmap face;		/* everything that does not move */
	long last;
	int cx, cy, tb;
	double R, rd, sub_r, sub_y;
	/* LCD: box, top text row, big digits, small seconds */
	int lx, ly, lw, lh, row_y, dig_y, dig_w, dig_h, sec_y, sec_w, sec_h, th;
	int dig_x[4], sec_x[2], colon_x;
} W;

/* A point "along" the direction deg (clockwise from 12) and "across" it. */
static XPoint at(double cx, double cy, double deg, double along, double across)
{
	double c = cos(deg * DEG), sn = sin(deg * DEG);

	return (XPoint){ cx + along * sn + across * c + 0.5, cy - along * c + across * sn + 0.5 };
}

static XPoint polar(double cx, double cy, double r, double deg)
{
	return at(cx, cy, deg, r, 0);
}

/* Pick a shade for a surface facing the direction deg. */
static unsigned long lit(const unsigned long *ramp, double deg)
{
	double f = (cos((deg - LIGHT) * DEG) + 1) / 2;

	return ramp[(int)(f * (NSHADE - 1) + 0.5)];
}

static void fg(struct ss *s, unsigned long c)
{
	XSetForeground(s->dpy, s->gc, c);
}

static void width(struct ss *s, int w)
{
	XSetLineAttributes(s->dpy, s->gc, w, LineSolid, CapButt, JoinMiter);
}

static void disc(struct ss *s, Drawable d, double x, double y, double r)
{
	XFillArc(s->dpy, d, s->gc, x - r + 0.5, y - r + 0.5, 2 * r, 2 * r, 0, FULL);
}

static void ring(struct ss *s, Drawable d, double x, double y, double r)
{
	XDrawArc(s->dpy, d, s->gc, x - r + 0.5, y - r + 0.5, 2 * r, 2 * r, 0, FULL);
}

static void poly(struct ss *s, Drawable d, XPoint *p, int n)
{
	XFillPolygon(s->dpy, d, s->gc, p, n, n > 4 ? Nonconvex : Convex, CoordModeOrigin);
}

static void line(struct ss *s, Drawable d, XPoint a, XPoint b)
{
	XDrawLine(s->dpy, d, s->gc, a.x, a.y, b.x, b.y);
}

static void ray(struct ss *s, Drawable d, double cx, double cy, double r0, double r1, double deg)
{
	line(s, d, polar(cx, cy, r0, deg), polar(cx, cy, r1, deg));
}

/*
 * A ring lit from the top left, drawn in short arcs. A raised edge is bright
 * where it faces the light; a sunken one (sign -1) is dark there.
 */
static void shaded_ring(struct ss *s, Drawable d, double x, double y, double r, int lw,
			const unsigned long *ramp, int sign)
{
	width(s, lw);
	for (int a = 0; a < 360; a += 10) {
		fg(s, lit(ramp, sign > 0 ? a + 5 : a + 185));
		XDrawArc(s->dpy, d, s->gc, x - r + 0.5, y - r + 0.5, 2 * r, 2 * r,
			 (90 - a - 10) * 64, 11 * 64);
	}
	width(s, 0);
}

static void text_at(struct ss *s, Drawable d, XFontStruct *f, int x, int y, const char *str)
{
	int n = strlen(str);

	XSetFont(s->dpy, s->gc, f->fid);
	XDrawString(s->dpy, d, s->gc, x - XTextWidth(f, str, n) / 2,
		    y + (f->ascent - f->descent) / 2, str, n);
	XSetFont(s->dpy, s->gc, s->font->fid);
}

void watch_init(struct ss *s)
{
	W.bg = ss_color(s, 0x04090b);
	W.strap = ss_color(s, 0x0b1518);
	W.strap_hi = ss_color(s, 0x172c32);
	W.strap_lo = ss_color(s, 0x040809);
	W.shadow = ss_color(s, 0x010304);
	W.bezel = ss_color(s, 0x0a1619);
	W.bezel_text = ss_color(s, 0x4f8f9b);
	W.north = ss_color(s, 0xd9a650);
	W.rehaut = ss_color(s, 0x0c1a1d);
	W.dial = ss_color(s, 0x050b0d);
	W.dial_tex = ss_color(s, 0x081315);
	W.glare = ss_color(s, 0x0f2125);
	W.tick = ss_color(s, 0x3d6670);
	W.lume = ss_color(s, 0x00e5ff);
	W.print = ss_color(s, 0xbcefff);
	W.sub = ss_color(s, 0x071114);
	W.sub_tex = ss_color(s, 0x0b1a1e);
	W.sub_ring = ss_color(s, 0x1d5866);
	W.needle_s = ss_color(s, 0x4d7680);
	W.lcd = ss_color(s, 0x0b2226);
	W.lcd_ghost = ss_color(s, 0x0f2a2c);
	W.lcd_text = ss_color(s, 0x7fe9f7);
	W.second = ss_color(s, 0xd9a650);
	W.text = ss_color(s, 0x7fb3bd);
	W.rule = ss_color(s, 0x1d3a42);
	for (int i = 0; i < NSHADE; i++) {
		double t = i / (NSHADE - 1.0);

		W.metal[i] = ss_mix(s, 0x050b0d, 0x41737d, t * t);
		W.steel[i] = ss_mix(s, 0x2a4a52, 0xeafcff, t);
	}
	W.last = -1;
}

int watch_height(struct ss *s, int w)
{
	return wm_title_h(s) + w + INFO_LINES * wm_line_h(s) + 10;
}

/* Bit i lights segment a..g, the usual seven-segment order. */
static const unsigned char segs[10] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };

static void digit(struct ss *s, Drawable d, int x, int y, int dw, int dh, int mask)
{
	static const float ends[7][4] = {
		{ 0, 0, 1, 0 }, { 1, 0, 1, .5 }, { 1, .5, 1, 1 }, { 0, 1, 1, 1 },
		{ 0, .5, 0, 1 }, { 0, 0, 0, .5 }, { 0, .5, 1, .5 },
	};
	double h = W.th / 2.0, gap = W.th * 0.3, slant = dh * 0.12;

	for (int i = 0; i < 7; i++) {
		double px, py, qx, qy, ux, uy, len;
		XPoint p[6];

		if (!(mask >> i & 1))
			continue;
		px = x + ends[i][0] * dw + (1 - ends[i][1]) * slant;
		py = y + ends[i][1] * dh;
		qx = x + ends[i][2] * dw + (1 - ends[i][3]) * slant;
		qy = y + ends[i][3] * dh;
		len = hypot(qx - px, qy - py);
		ux = (qx - px) / len;
		uy = (qy - py) / len;
		/* A long hexagon, so neighbouring segments meet in a mitre. */
		p[0] = (XPoint){ px + ux * gap + 0.5, py + uy * gap + 0.5 };
		p[1] = (XPoint){ px + ux * (gap + h) - uy * h + 0.5, py + uy * (gap + h) + ux * h + 0.5 };
		p[2] = (XPoint){ qx - ux * (gap + h) - uy * h + 0.5, qy - uy * (gap + h) + ux * h + 0.5 };
		p[3] = (XPoint){ qx - ux * gap + 0.5, qy - uy * gap + 0.5 };
		p[4] = (XPoint){ qx - ux * (gap + h) + uy * h + 0.5, qy - uy * (gap + h) - ux * h + 0.5 };
		p[5] = (XPoint){ px + ux * (gap + h) + uy * h + 0.5, py + uy * (gap + h) - ux * h + 0.5 };
		XFillPolygon(s->dpy, d, s->gc, p, 6, Convex, CoordModeOrigin);
	}
}

static void lcd_digits(struct ss *s, Drawable d, const int *v, int colon)
{
	for (int i = 0; i < 4; i++)
		digit(s, d, W.dig_x[i], W.dig_y, W.dig_w, W.dig_h, v ? segs[v[i]] : 0x7f);
	for (int i = 0; i < 2; i++)
		digit(s, d, W.sec_x[i], W.sec_y, W.sec_w, W.sec_h, v ? segs[v[4 + i]] : 0x7f);
	if (colon) {
		int c = W.th > 2 ? W.th : 2;

		XFillRectangle(s->dpy, d, s->gc, W.colon_x + W.dig_h * 0.08, W.dig_y + W.dig_h * 0.28, c, c);
		XFillRectangle(s->dpy, d, s->gc, W.colon_x, W.dig_y + W.dig_h * 0.7, c, c);
	}
}

static void layout_lcd(struct ss *s)
{
	int pad = 3, fh = s->small->ascent + s->small->descent;
	double bw;

	W.lw = W.rd * 0.86;
	bw = (W.lw - 2 * pad - 2) / 7.5;	/* the digits span 7.5 widths, slant included */
	W.dig_w = bw;
	W.dig_h = bw * 1.75;
	W.sec_w = bw * 0.65;
	W.sec_h = W.dig_h * 0.62;
	W.th = bw * 0.2 > 2 ? bw * 0.2 : 2;
	W.lh = pad + fh + 2 + W.dig_h + pad + 1;
	W.lx = W.cx - W.lw / 2;
	W.ly = W.cy + W.rd * 0.22;
	W.row_y = W.ly + pad + fh / 2;
	W.dig_y = W.ly + pad + fh + 2;
	W.sec_y = W.dig_y + W.dig_h - W.sec_h;
	W.dig_x[0] = W.lx + pad + 1;
	W.dig_x[1] = W.dig_x[0] + bw * 1.3;
	W.colon_x = W.dig_x[1] + bw * 1.25;
	W.dig_x[2] = W.colon_x + bw * 0.5;
	W.dig_x[3] = W.dig_x[2] + bw * 1.3;
	W.sec_x[0] = W.dig_x[3] + bw * 1.4;
	W.sec_x[1] = W.sec_x[0] + W.sec_w * 1.35;
}

static void draw_strap(struct ss *s, Drawable d, int w)
{
	int top = W.tb, bot = W.tb + w;
	double w0 = w * 0.25, w1 = w * 0.30, reach = W.R * 0.95;

	/* Ribbed resin, a little wider where it meets the case. */
	for (int y = top; y < bot; y++) {
		double dy = y > W.cy ? y - W.cy : W.cy - y;
		double k = dy > reach ? (dy - reach) / (w / 2.0 - reach) : 0;
		int hw = w1 + (w0 - w1) * (k > 1 ? 1 : k), phase = (y - top) % 7;

		fg(s, phase == 0 ? W.strap_hi : phase >= 5 ? W.strap_lo : W.strap);
		XFillRectangle(s->dpy, d, s->gc, W.cx - hw, y, 2 * hw, 1);
		fg(s, W.strap_lo);
		XFillRectangle(s->dpy, d, s->gc, W.cx - hw, y, 2, 1);
		XFillRectangle(s->dpy, d, s->gc, W.cx + hw - 2, y, 2, 1);
	}
	fg(s, W.strap_lo);
	XFillRectangle(s->dpy, d, s->gc, W.cx - 1, top, 2, W.cy - W.R - top);
	XFillRectangle(s->dpy, d, s->gc, W.cx - 1, W.cy + W.R, 2, bot - W.cy - W.R);
}

static void draw_case(struct ss *s, Drawable d)
{
	double rv = W.R * 1.06, ri = rv * 0.90;
	XPoint o[8], in[8];

	/* Lugs that hold the strap. */
	for (int i = 0; i < 2; i++) {
		double deg = i * 180;
		XPoint q[4] = {
			at(W.cx, W.cy, deg, ri, -W.R * 0.62), at(W.cx, W.cy, deg, rv * 1.04, -W.R * 0.52),
			at(W.cx, W.cy, deg, rv * 1.04, W.R * 0.52), at(W.cx, W.cy, deg, ri, W.R * 0.62),
		};

		fg(s, lit(W.metal, deg));
		poly(s, d, q, 4);
		fg(s, W.metal[3]);
		line(s, d, at(W.cx, W.cy, deg, rv * 1.0, -W.R * 0.5), at(W.cx, W.cy, deg, rv * 1.0, W.R * 0.5));
	}

	/* Buttons in deep guards at 2, 4, 8 and 10 o'clock. */
	for (int i = 0; i < 4; i++) {
		double deg = 60 + 60 * i + (i > 1) * 60, bw = W.R * 0.075;
		XPoint g[4] = {
			at(W.cx, W.cy, deg, ri, -W.R * 0.2), at(W.cx, W.cy, deg, rv * 1.07, -W.R * 0.16),
			at(W.cx, W.cy, deg, rv * 1.07, W.R * 0.16), at(W.cx, W.cy, deg, ri, W.R * 0.2),
		};
		XPoint b[4] = {
			at(W.cx, W.cy, deg, ri, -bw), at(W.cx, W.cy, deg, rv * 1.12, -bw),
			at(W.cx, W.cy, deg, rv * 1.12, bw), at(W.cx, W.cy, deg, ri, bw),
		};

		fg(s, W.steel[3]);
		poly(s, d, b, 4);
		fg(s, lit(W.steel, deg - 90));
		line(s, d, b[0], b[1]);
		fg(s, W.steel[0]);
		for (int k = 0; k < 3; k++)
			line(s, d, at(W.cx, W.cy, deg, rv * (1.085 + k * 0.012), -bw),
			     at(W.cx, W.cy, deg, rv * (1.085 + k * 0.012), bw));
		fg(s, lit(W.metal, deg));
		poly(s, d, g, 4);
		fg(s, lit(W.metal, deg - 90));
		line(s, d, g[0], g[1]);
		fg(s, lit(W.metal, deg + 90));
		line(s, d, g[2], g[3]);
		fg(s, W.metal[0]);
		line(s, d, at(W.cx, W.cy, deg, rv * 1.03, -bw), at(W.cx, W.cy, deg, rv * 1.03, bw));
	}

	/* An octagon with a chamfer on every side, each lit by its own angle. */
	for (int i = 0; i < 8; i++) {
		o[i] = polar(W.cx, W.cy, rv, 22.5 + 45 * i);
		in[i] = polar(W.cx, W.cy, ri, 22.5 + 45 * i);
	}
	fg(s, W.metal[4]);
	poly(s, d, in, 8);
	for (int i = 0; i < 8; i++) {
		XPoint q[4] = { o[i], o[(i + 1) % 8], in[(i + 1) % 8], in[i] };

		fg(s, lit(W.metal, 67.5 + 45 * i));
		poly(s, d, q, 4);
	}
	fg(s, W.metal[1]);
	XDrawLines(s->dpy, d, s->gc, o, 8, CoordModeOrigin);
	line(s, d, o[7], o[0]);
	shaded_ring(s, d, W.cx, W.cy, W.R * 0.86, 3, W.metal, -1);
}

static void draw_bezel(struct ss *s, Drawable d)
{
	static const char *cardinal[] = { "N", "E", "S", "W" };
	double rb = W.R * 0.82, ri = W.R * 0.64;
	char num[4];

	fg(s, W.bezel);
	disc(s, d, W.cx, W.cy, rb);
	shaded_ring(s, d, W.cx, W.cy, rb - 1, 3, W.metal, 1);

	/* A compass bezel: a tick every 5 degrees, bearings in tens. */
	for (int a = 0; a < 360; a += 5) {
		fg(s, a % 30 ? W.tick : W.bezel_text);
		ray(s, d, W.cx, W.cy, rb - (a % 30 ? W.R * 0.05 : W.R * 0.075), rb - 3, a);
	}
	for (int a = 0; a < 360; a += 30) {
		XPoint p = polar(W.cx, W.cy, (rb - W.R * 0.075 + ri) / 2, a);

		if (a % 90) {
			snprintf(num, sizeof num, "%d", a / 10);
			fg(s, W.tick);
			text_at(s, d, s->small, p.x, p.y, num);
		} else {
			fg(s, a ? W.print : W.north);
			text_at(s, d, s->bold, p.x, p.y, cardinal[a / 90]);
		}
	}

	shaded_ring(s, d, W.cx, W.cy, ri, 2, W.metal, -1);
	fg(s, W.rehaut);
	disc(s, d, W.cx, W.cy, ri - 1);
	for (int i = 0; i < 60; i++) {
		fg(s, i % 5 ? W.tick : W.print);
		ray(s, d, W.cx, W.cy, i % 5 ? ri - W.R * 0.035 : ri - W.R * 0.055, ri - 2, i * 6);
	}
}

static void draw_screws(struct ss *s, Drawable d)
{
	for (int i = 0; i < 4; i++) {
		XPoint c = polar(W.cx, W.cy, W.R * 0.83, 45 + 90 * i), hex[6];
		double r = W.R * 0.045 + 1;

		for (int k = 0; k < 6; k++)
			hex[k] = polar(c.x, c.y, r * 1.45, 30 + 60 * k + 15 * i);
		fg(s, W.metal[0]);
		poly(s, d, hex, 6);
		fg(s, W.steel[2]);
		disc(s, d, c.x, c.y, r);
		shaded_ring(s, d, c.x, c.y, r - 1, 1, W.steel, 1);
		fg(s, W.shadow);
		width(s, r > 5 ? 2 : 1);
		ray(s, d, c.x, c.y, -r * 0.7, r * 0.7, 20 + 35 * i);
		width(s, 0);
	}
}

/* A raised marker: a shadow, a polished frame, then lume. */
static void marker(struct ss *s, Drawable d, double deg, double r0, double r1, double hw)
{
	double dx = 1 + W.R * 0.006, dy = 1 + W.R * 0.012, e = hw > 4 ? 1.5 : 1;
	XPoint q[4] = {
		at(W.cx, W.cy, deg, r0, -hw * 0.75), at(W.cx, W.cy, deg, r1, -hw),
		at(W.cx, W.cy, deg, r1, hw), at(W.cx, W.cy, deg, r0, hw * 0.75),
	};
	XPoint l[4] = {
		at(W.cx, W.cy, deg, r0 + e, -hw * 0.75 + e), at(W.cx, W.cy, deg, r1 - e, -hw + e),
		at(W.cx, W.cy, deg, r1 - e, hw - e), at(W.cx, W.cy, deg, r0 + e, hw * 0.75 - e),
	};
	XPoint sh[4];

	for (int i = 0; i < 4; i++)
		sh[i] = (XPoint){ q[i].x + dx, q[i].y + dy };
	fg(s, W.shadow);
	poly(s, d, sh, 4);
	fg(s, lit(W.steel, deg + 180));
	poly(s, d, q, 4);
	fg(s, W.lume);
	poly(s, d, l, 4);
}

static void draw_dial(struct ss *s, Drawable d)
{
	double rd = W.rd;

	fg(s, W.dial);
	disc(s, d, W.cx, W.cy, rd);
	fg(s, W.dial_tex);
	for (double r = 4; r < rd - 2; r += 3)
		ring(s, d, W.cx, W.cy, r);
	shaded_ring(s, d, W.cx, W.cy, rd, 2, W.metal, -1);

	for (int i = 0; i < 12; i++) {
		if (i == 6)
			continue;	/* the LCD sits there */
		if (i == 0) {
			marker(s, d, 0, rd * 0.74, rd * 0.95, rd * 0.11);
			fg(s, W.dial);
			width(s, 2);
			ray(s, d, W.cx, W.cy, rd * 0.75, rd * 0.94, 0);
			width(s, 0);
		} else {
			marker(s, d, i * 30, rd * 0.77, rd * 0.95, rd * (i % 3 ? 0.05 : 0.065));
		}
	}

	/* Thermometer scale, 20 to 100 C, over the logo. */
	fg(s, W.tick);
	XDrawArc(s->dpy, d, s->gc, W.cx - rd * 0.70, W.cy - rd * 0.70, rd * 1.4, rd * 1.4,
		 50 * 64, 80 * 64);
	for (int k = 0; k <= 10; k++)
		ray(s, d, W.cx, W.cy, rd * (k % 5 ? 0.67 : 0.64), rd * 0.70, -40 + 8 * k);

	fg(s, W.print);
	text_at(s, d, s->bold, W.cx, W.cy - rd * 0.44, "ZEK-SS");
	fg(s, W.bezel_text);
	text_at(s, d, s->small, W.cx, W.ly + W.lh + s->small->ascent - 1, "x86_64");

	/* A faint reflection on the crystal. */
	fg(s, W.glare);
	width(s, 2);
	XDrawArc(s->dpy, d, s->gc, W.cx - rd * 0.9, W.cy - rd * 0.9, rd * 1.8, rd * 1.8,
		 105 * 64, 55 * 64);
	width(s, 0);
}

static void subdial(struct ss *s, Drawable d, double x, const char *label)
{
	double r = W.sub_r, y = W.sub_y;

	fg(s, W.sub);
	disc(s, d, x, y, r);
	fg(s, W.sub_tex);
	for (double k = 2; k < r - 2; k += 2)
		ring(s, d, x, y, k);
	shaded_ring(s, d, x, y, r, 2, W.metal, -1);
	fg(s, W.sub_ring);
	ring(s, d, x, y, r + 1);
	fg(s, W.bezel_text);
	text_at(s, d, s->small, x, y - r - s->small->ascent / 2 - 3, label);
}

static void draw_subdials(struct ss *s, Drawable d)
{
	double r = W.sub_r, lx = W.cx - W.rd * 0.45, rx = W.cx + W.rd * 0.45;

	subdial(s, d, lx, "COMP");
	subdial(s, d, rx, "UTC");
	for (int a = 0; a < 360; a += 30) {
		fg(s, a ? W.tick : W.north);
		ray(s, d, lx, W.sub_y, r * (a % 90 ? 0.78 : 0.62), r * 0.92, a);
	}
	for (int i = 0; i < 24; i++) {
		fg(s, i % 6 ? W.tick : W.print);
		ray(s, d, rx, W.sub_y, r * (i % 6 ? 0.8 : 0.62), r * 0.92, i * 15);
	}
}

/* The recessed LCD window with every segment faintly visible. */
static void draw_lcd_frame(struct ss *s, Drawable d)
{
	fg(s, W.lcd);
	XFillRectangle(s->dpy, d, s->gc, W.lx, W.ly, W.lw, W.lh);
	fg(s, W.shadow);
	XFillRectangle(s->dpy, d, s->gc, W.lx - 2, W.ly - 2, W.lw + 4, 2);
	XFillRectangle(s->dpy, d, s->gc, W.lx - 2, W.ly, 2, W.lh);
	fg(s, W.metal[9]);
	XFillRectangle(s->dpy, d, s->gc, W.lx - 2, W.ly + W.lh, W.lw + 4, 1);
	XFillRectangle(s->dpy, d, s->gc, W.lx + W.lw, W.ly - 1, 1, W.lh + 1);
	fg(s, W.lcd_ghost);
	lcd_digits(s, d, NULL, 1);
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
	W.R = w * 0.42;
	W.rd = W.R * 0.58;
	W.sub_r = W.rd * 0.24;
	W.sub_y = W.cy - W.rd * 0.04;
	layout_lcd(s);

	W.face = XCreatePixmap(s->dpy, s->win, w, W.tb + w, s->depth);
	fg(s, W.bg);
	XFillRectangle(s->dpy, W.face, s->gc, 0, 0, w, W.tb + w);
	draw_strap(s, W.face, w);
	draw_case(s, W.face);
	draw_bezel(s, W.face);
	draw_dial(s, W.face);
	draw_screws(s, W.face);
	draw_subdials(s, W.face);
	draw_lcd_frame(s, W.face);
	W.last = -1;
}

/* A faceted sword hand with a lume strip, over its own shadow. */
static void hand(struct ss *s, Drawable d, double deg, double len, double w)
{
	double dx = 1 + W.R * 0.012, dy = 2 + W.R * 0.018;
	XPoint tail = at(W.cx, W.cy, deg, -0.14 * len, 0), tip = at(W.cx, W.cy, deg, len, 0);
	XPoint tl = at(W.cx, W.cy, deg, -0.14 * len, -0.3 * w), tr = at(W.cx, W.cy, deg, -0.14 * len, 0.3 * w);
	XPoint sl = at(W.cx, W.cy, deg, 0.72 * len, -0.5 * w), sr = at(W.cx, W.cy, deg, 0.72 * len, 0.5 * w);
	XPoint out[5] = { tl, sl, tip, sr, tr }, half[4];
	XPoint lume[4] = {
		at(W.cx, W.cy, deg, 0.24 * len, -0.16 * w), at(W.cx, W.cy, deg, 0.70 * len, -0.28 * w),
		at(W.cx, W.cy, deg, 0.70 * len, 0.28 * w), at(W.cx, W.cy, deg, 0.24 * len, 0.16 * w),
	};

	for (int i = 0; i < 5; i++)
		out[i] = (XPoint){ out[i].x + dx, out[i].y + dy };
	fg(s, W.shadow);
	poly(s, d, out, 5);

	half[0] = tail, half[1] = tl, half[2] = sl, half[3] = tip;
	fg(s, lit(W.steel, deg - 90));
	poly(s, d, half, 4);
	half[1] = tr, half[2] = sr;
	fg(s, lit(W.steel, deg + 90));
	poly(s, d, half, 4);
	fg(s, W.lume);
	poly(s, d, lume, 4);
}

static void draw_needles(struct ss *s, Drawable d, const struct tm *utc, double heading)
{
	double r = W.sub_r, lx = W.cx - W.rd * 0.45, rx = W.cx + W.rd * 0.45, y = W.sub_y;
	double north = -heading;
	XPoint tip = polar(lx, y, r * 0.85, north), tail = polar(lx, y, r * 0.85, north + 180);
	XPoint l = polar(lx, y, r * 0.17, north - 90), rr = polar(lx, y, r * 0.17, north + 90);

	fg(s, W.north);
	poly(s, d, (XPoint[]){ tip, l, rr }, 3);
	fg(s, W.needle_s);
	poly(s, d, (XPoint[]){ tail, l, rr }, 3);

	fg(s, W.lume);
	width(s, 2);
	ray(s, d, rx, y, -r * 0.2, r * 0.8, (utc->tm_hour + utc->tm_min / 60.0) * 15);
	width(s, 0);
	fg(s, W.steel[10]);
	disc(s, d, lx, y, r * 0.12 + 1);
	disc(s, d, rx, y, r * 0.12 + 1);
}

static void draw_thermo(struct ss *s, Drawable d)
{
	double t = host.temp < 20 ? 20 : host.temp > 100 ? 100 : host.temp;
	double deg = -40 + (t - 20);

	fg(s, W.second);
	poly(s, d, (XPoint[]){ polar(W.cx, W.cy, W.rd * 0.69, deg),
			       at(W.cx, W.cy, deg, W.rd * 0.62, -W.rd * 0.03),
			       at(W.cx, W.cy, deg, W.rd * 0.62, W.rd * 0.03) }, 3);
}

static void draw_lcd(struct ss *s, Drawable d, const struct tm *tm, double heading)
{
	int v[6] = { tm->tm_hour / 10, tm->tm_hour % 10, tm->tm_min / 10, tm->tm_min % 10,
		     tm->tm_sec / 10, tm->tm_sec % 10 };
	char day[8], row[24];
	int fw = XTextWidth(s->small, "0", 1);

	strftime(day, sizeof day, "%a", tm);
	for (char *c = day; *c; c++)
		*c = *c >= 'a' && *c <= 'z' ? *c - 32 : *c;
	snprintf(row, sizeof row, "%s %2d %03d", day, tm->tm_mday, (int)(heading + 360.5) % 360);
	if ((int)strlen(row) * fw > W.lw - 4)
		snprintf(row, sizeof row, "%s %d", day, tm->tm_mday);
	fg(s, W.lcd_text);
	text_at(s, d, s->small, W.cx, W.row_y, row);
	lcd_digits(s, d, v, 1);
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

	fg(s, W.bg);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, y, p->w, p->h - y);
	fg(s, W.rule);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, y, p->w, 1);
	fg(s, W.text);
	for (int i = 0; i < INFO_LINES; i++)
		XDrawString(s->dpy, p->pm, s->gc, 10, y + 5 + s->font->ascent + i * lh,
			    l[i], strlen(l[i]));
}

/* Redraws once a second, or when forced; returns 1 if the pixmap changed. */
int watch_draw(struct ss *s, struct panel *p, int force)
{
	time_t now = time(NULL);
	struct tm tm, utc;
	double heading, t = now, sec;
	char right[16];
	XPoint a, b;

	if (now == W.last && !force)
		return 0;
	W.last = now;
	localtime_r(&now, &tm);
	gmtime_r(&now, &utc);
	heading = 40 + 25 * sin(t / 37) + 6 * sin(t / 9);
	sec = tm.tm_sec * 6;

	XCopyArea(s->dpy, W.face, p->pm, s->gc, 0, 0, p->w, W.tb + p->w, 0, 0);
	draw_thermo(s, p->pm);
	draw_needles(s, p->pm, &utc, heading);
	draw_lcd(s, p->pm, &tm, heading);

	hand(s, p->pm, (tm.tm_hour % 12 + tm.tm_min / 60.0) * 30, W.rd * 0.56, W.rd * 0.15);
	hand(s, p->pm, (tm.tm_min + tm.tm_sec / 60.0) * 6, W.rd * 0.90, W.rd * 0.11);

	a = polar(W.cx, W.cy, -W.rd * 0.22, sec);
	b = polar(W.cx, W.cy, W.rd * 0.94, sec);
	fg(s, W.shadow);
	width(s, 2);
	XDrawLine(s->dpy, p->pm, s->gc, a.x + 2, a.y + 3, b.x + 2, b.y + 3);
	fg(s, W.second);
	line(s, p->pm, a, b);
	width(s, 0);
	a = polar(W.cx, W.cy, -W.rd * 0.16, sec);
	disc(s, p->pm, a.x, a.y, W.rd * 0.05 + 1);
	fg(s, W.lume);
	a = polar(W.cx, W.cy, W.rd * 0.76, sec);
	disc(s, p->pm, a.x, a.y, W.rd * 0.03 + 1);

	fg(s, W.steel[6]);
	disc(s, p->pm, W.cx, W.cy, W.rd * 0.07 + 2);
	fg(s, W.steel[14]);
	disc(s, p->pm, W.cx - 1, W.cy - 1, W.rd * 0.035 + 1);
	fg(s, W.second);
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
	if (W.face)
		XFreePixmap(s->dpy, W.face);
	p->pm = 0;
	W.face = 0;
}
