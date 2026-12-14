/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

/*
 * Ground tracks of the Earth window's satellites on a flat map, with the
 * real day and night. The map with its shading is redrawn every few
 * seconds; the tracks and craft are drawn over a copy of it each frame.
 */

#define INFO_LINES 3
#define NLIGHT 16
#define SHADE_EVERY 10		/* seconds; the terminator moves 0.25 degrees a minute */
#define PAST 30.0		/* seconds of track behind each craft */
#define AHEAD 12.0
#define STEP 0.4
#define NPTS ((int)((PAST + AHEAD) / STEP) + 2)
#define RATE 15			/* redraws a second; the craft move a pixel or two each */

enum { OCEAN, LAND, COAST, GRID, NKIND };

static const struct {
	const char *id;
	double lat, lon;
} stations[] = {
	{ "GDS", 35.43, -116.89 }, { "MAD", 40.43, -4.25 }, { "CBR", -35.40, 148.98 },
};

static struct {
	unsigned long pal[NKIND][NLIGHT], lights, bg, track, track_dim, craft, label, sun, station;
	unsigned long text, rule;
	unsigned char *land;
	XImage *img;
	Pixmap base;
	int mw, mh, tb;
	time_t shaded;
	long tick;
} G;

void map_init(struct ss *s)
{
	static const unsigned int day[NKIND] = { 0x0b2c35, 0x1f7f8e, 0x58c9d8, 0x123a44 };
	static const unsigned int night[NKIND] = { 0x03090b, 0x0a2227, 0x1a4a52, 0x081a1e };

	for (int k = 0; k < NKIND; k++)
		for (int i = 0; i < NLIGHT; i++)
			G.pal[k][i] = ss_mix(s, night[k], day[k], i / (NLIGHT - 1.0));
	G.lights = ss_color(s, 0xb58a45);
	G.bg = ss_color(s, 0x04090b);
	G.track = ss_color(s, 0x00e5ff);
	G.track_dim = ss_color(s, 0x1d5866);
	G.craft = ss_color(s, 0xd8f9ff);
	G.label = ss_color(s, 0x7fe9f7);
	G.sun = ss_color(s, 0xd9a650);
	G.station = ss_color(s, 0xd9a650);
	G.text = ss_color(s, 0x7fb3bd);
	G.rule = ss_color(s, 0x1d3a42);
}

int map_height(struct ss *s, int w)
{
	return wm_title_h(s) + w / 2 + INFO_LINES * wm_line_h(s) + 10;
}

static int x_of(double lon)
{
	return (lon + 180) / 360 * G.mw;
}

static int y_of(double lat)
{
	return G.tb + (90 - lat) / 180 * G.mh;
}

static unsigned int scatter(unsigned int x, unsigned int y)
{
	unsigned int h = x * 73856093u ^ y * 19349663u;

	h ^= h >> 13;
	h *= 0x5bd1e995u;
	return h ^ h >> 15;
}

/* Land, sea and coast, lit by the real Sun, with a few towns at night. */
static void shade(struct ss *s)
{
	double dec = astro.sun_dec * DEG, sd = sin(dec), cd = cos(dec);

	for (int y = 0; y < G.mh; y++) {
		double lat = (90 - (y + 0.5) * 180.0 / G.mh) * DEG, a = sin(lat) * sd, b = cos(lat) * cd;
		const unsigned char *row = G.land + y * G.mw;

		for (int x = 0; x < G.mw; x++) {
			double lon = ((x + 0.5) * 360.0 / G.mw - 180) * DEG;
			double c = a + b * cos(lon - astro.sun_lon * DEG);
			double k = (c + 0.1) / 0.2;	/* about 6 degrees of twilight */
			int kind = row[x] ? LAND : OCEAN;
			int light;
			unsigned long px;

			if (row[x] != (x + 1 < G.mw ? row[x + 1] : row[0]) ||
			    (y + 1 < G.mh && row[x] != row[x + G.mw]))
				kind = COAST;
			else if (!row[x] && ((x + 1) * 12 / G.mw != x * 12 / G.mw ||
					     (y + 1) * 6 / G.mh != y * 6 / G.mh))
				kind = GRID;	/* every 30 degrees */
			k = k < 0 ? 0 : k > 1 ? 1 : k;
			light = 2 + k * k * (3 - 2 * k) * (NLIGHT - 3);
			px = G.pal[kind][light];
			/* Sparse lights on land after dark, the same ones every night. */
			if (kind == LAND && k < 0.3 && scatter(x, y) % 41 == 0)
				px = G.lights;
			XPutPixel(G.img, x, y, px);
		}
	}
	XPutImage(s->dpy, G.base, s->gc, G.img, 0, 0, 0, 0, G.mw, G.mh);
}

void map_resize(struct ss *s, struct panel *p, int w)
{
	map_free(s, p);
	p->w = w;
	p->h = map_height(s, w);
	p->pm = XCreatePixmap(s->dpy, s->win, p->w, p->h, s->depth);
	G.tb = wm_title_h(s);
	G.mw = w;
	G.mh = w / 2;
	G.land = calloc((size_t)G.mw * G.mh, 1);
	G.img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, NULL, G.mw, G.mh, 32, 0);
	if (G.img)
		G.img->data = malloc((size_t)G.img->bytes_per_line * G.mh);
	G.base = XCreatePixmap(s->dpy, s->win, G.mw, G.mh, s->depth);
	if (G.land)
		land_rasterize(G.land, G.mw, G.mh);
	if (G.land && G.img && G.img->data)
		shade(s);
	G.shaded = time(NULL);
	G.tick = -1;
}

static void fmt_lat(char *buf, int n, double lat)
{
	snprintf(buf, n, "%4.1f%c", fabs(lat), lat < 0 ? 'S' : 'N');
}

static void fmt_lon(char *buf, int n, double lon)
{
	snprintf(buf, n, "%05.1f%c", fabs(lon), lon < 0 ? 'W' : 'E');
}

/* A polyline that wraps at the map edge instead of crossing it. */
static void track(struct ss *s, Drawable d, const XPoint *pt, int n)
{
	int from = 0;

	for (int i = 1; i <= n; i++)
		if (i == n || abs(pt[i].x - pt[i - 1].x) > G.mw / 2) {
			if (i - from > 1)
				XDrawLines(s->dpy, d, s->gc, (XPoint *)pt + from, i - from, CoordModeOrigin);
			from = i;
		}
}

/* Readouts flow onto as many of the info lines as the window has room for. */
static void draw_info(struct ss *s, struct panel *p, double t)
{
	char item[12][48], a[16], b[16];
	int y = G.tb + G.mh, lh = wm_line_h(s), n = 0, row = 0, x = 10;
	int cw = XTextWidth(s->font, "M", 1);
	double lat, lon;
	const char *id;

	for (int i = 0; n < 8 && (id = planet_subpoint(EARTH, i, t, &lat, &lon)); i++) {
		fmt_lat(a, sizeof a, lat);
		fmt_lon(b, sizeof b, lon);
		snprintf(item[n++], sizeof item[0], "%s %s %s", id, a, b);
	}
	fmt_lat(a, sizeof a, astro.sun_dec);
	fmt_lon(b, sizeof b, astro.sun_lon);
	snprintf(item[n++], sizeof item[0], "SUN %s %s", a, b);
	fmt_hms(a, sizeof a, astro.gmst);
	snprintf(item[n++], sizeof item[0], "GMST %s", a);
	fmt_lon(a, sizeof a, remainder(astro.sun_lon - 90, 360));
	snprintf(item[n++], sizeof item[0], "dawn %s", a);
	fmt_lon(a, sizeof a, remainder(astro.sun_lon + 90, 360));
	snprintf(item[n++], sizeof item[0], "dusk %s", a);

	XSetForeground(s->dpy, s->gc, G.bg);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, y, p->w, p->h - y);
	XSetForeground(s->dpy, s->gc, G.rule);
	XFillRectangle(s->dpy, p->pm, s->gc, 0, y, p->w, 1);
	XSetForeground(s->dpy, s->gc, G.text);
	for (int i = 0; i < n; i++) {
		int len = strlen(item[i]), w = len * cw;

		if (x > 10 && x + w > p->w - 10) {
			if (++row == INFO_LINES)
				break;
			x = 10;
		}
		XDrawString(s->dpy, p->pm, s->gc, x, y + 5 + s->font->ascent + row * lh, item[i], len);
		x += w + 3 * cw;
	}
}

/* Returns 1 if the pixmap changed. */
int map_draw(struct ss *s, struct panel *p, double t, int force)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;
	XPoint pt[NPTS];
	double lat, lon;
	const char *id;
	char right[32];
	int sx, sy;

	if ((long)(t * RATE) == G.tick && !force)
		return 0;
	G.tick = t * RATE;
	if (time(NULL) - G.shaded >= SHADE_EVERY && G.img && G.img->data && G.land) {
		shade(s);
		G.shaded = time(NULL);
	}
	XCopyArea(dpy, G.base, p->pm, gc, 0, 0, G.mw, G.mh, 0, G.tb);

	/* The Sun and the three deep space antennas. */
	sx = x_of(astro.sun_lon);
	sy = y_of(astro.sun_dec);
	XSetForeground(dpy, gc, G.sun);
	XFillArc(dpy, p->pm, gc, sx - 4, sy - 4, 9, 9, 0, 360 * 64);
	XDrawArc(dpy, p->pm, gc, sx - 7, sy - 7, 14, 14, 0, 360 * 64);
	XSetFont(dpy, gc, s->small->fid);
	for (size_t i = 0; i < sizeof stations / sizeof stations[0]; i++) {
		int x = x_of(stations[i].lon), y = y_of(stations[i].lat);
		XPoint tri[3] = { { x, y - 4 }, { x - 4, y + 3 }, { x + 4, y + 3 } };

		XSetForeground(dpy, gc, G.station);
		XFillPolygon(dpy, p->pm, gc, tri, 3, Convex, CoordModeOrigin);
		XDrawString(dpy, p->pm, gc, x + 6, y + 4, stations[i].id, 3);
	}

	for (int i = 0; (id = planet_subpoint(EARTH, i, t, &lat, &lon)); i++) {
		int n = 0, now = 0, x, y;

		for (double dt = -PAST; dt <= AHEAD; dt += STEP, n++) {
			planet_subpoint(EARTH, i, t + dt, &lat, &lon);
			pt[n] = (XPoint){ x_of(lon), y_of(lat) };
			if (dt <= 0)
				now = n;
		}
		XSetForeground(dpy, gc, G.track_dim);
		track(s, p->pm, pt + now, n - now);
		XSetForeground(dpy, gc, G.track);
		track(s, p->pm, pt, now + 1);

		planet_subpoint(EARTH, i, t, &lat, &lon);
		x = x_of(lon);
		y = y_of(lat);
		XSetForeground(dpy, gc, G.craft);
		XFillRectangle(dpy, p->pm, gc, x - 2, y - 2, 5, 5);
		XDrawArc(dpy, p->pm, gc, x - 6, y - 6, 12, 12, 0, 360 * 64);
		XSetForeground(dpy, gc, G.label);
		XDrawString(dpy, p->pm, gc, x + 8 + (x > G.mw - 50) * -50, y - 6, id, strlen(id));
	}
	XSetFont(dpy, gc, s->font->fid);

	draw_info(s, p, t);
	/* The ground turns once every two minutes here, as in the Earth window. */
	snprintf(right, sizeof right, "ZK x%d", 86164 / 120);
	wm_frame(s, p, "track: earth", right);
	return 1;
}

void map_free(struct ss *s, struct panel *p)
{
	if (p->pm)
		XFreePixmap(s->dpy, p->pm);
	if (G.base)
		XFreePixmap(s->dpy, G.base);
	if (G.img)
		XDestroyImage(G.img);
	free(G.land);
	p->pm = G.base = 0;
	G.img = NULL;
	G.land = NULL;
}
