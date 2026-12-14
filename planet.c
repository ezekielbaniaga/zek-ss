/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

#define MW 512			/* surface map size, equirectangular */
#define MH 256
#define NKIND 16		/* distinct surface values a map may hold */
#define NSHADE 32
#define NRIM 8
#define NTRAIL 14
#define NSTARS 90
#define MAXSAT 5
#define ORBIT_PTS 180
#define INFO_LINES 5
#define INFO_LEN 48

struct sat {
	const char *id, *name;
	double r, incl, node, phase;
	int moon;		/* a natural moon: drawn as a rock, labelled by name */
	double v[3];		/* view space, in planet radii */
};

static struct sat earth_sats[] = {
	{ "ZK-1", "AURORA",   1.30, 51.6 * DEG,  20 * DEG, 0.0, 0, { 0 } },
	{ "ZK-2", "POLARIS",  1.45, 97.8 * DEG, 110 * DEG, 2.1, 0, { 0 } },
	{ "ZK-3", "KESTREL",  1.60, 28.5 * DEG, 250 * DEG, 4.0, 0, { 0 } },
	{ "ZK-4", "MERIDIAN", 1.72, 63.4 * DEG, 320 * DEG, 1.0, 0, { 0 } },
	{ "ZK-5", "HALCYON",  1.84,  4.0 * DEG,   0 * DEG, 3.3, 0, { 0 } },
};

static struct sat mars_sats[] = {
	{ "MRO", "MRO",       1.22, 92.6 * DEG,  40 * DEG, 0.5, 0, { 0 } },
	{ "TGO", "TGO",       1.32, 74.0 * DEG, 300 * DEG, 4.1, 0, { 0 } },
	{ "MVN", "MAVEN",     1.42, 75.0 * DEG, 200 * DEG, 2.0, 0, { 0 } },
	{ "PHB", "PHOBOS",    1.62,  1.1 * DEG,   0 * DEG, 1.2, 1, { 0 } },
	{ "DMS", "DEIMOS",    1.86,  1.8 * DEG,   0 * DEG, 3.7, 1, { 0 } },
};

/* One disc pixel: where it falls on the map before rotation, and its light. */
struct px {
	unsigned short lon;	/* map x, 1/64 pixel units */
	unsigned char lat, shade;
};

struct body {
	const char *title;
	struct sat *sats;
	int nsat;
	double day;		/* seconds per turn on screen */
	double tilt, pitch;	/* axis tilt in the screen plane, and toward us */
	double radius, gm;	/* km, km^3/s^2, for telemetry */
	unsigned int rim_rgb;
	void (*info)(char (*line)[INFO_LEN]);

	unsigned char map[MW * MH];
	unsigned long pal[NKIND][NSHADE], rim[NRIM];
	float star_pos[NSTARS][2];
	double sp, cp, st, ct, rot;

	int side, tb, cx, cy, R, d;
	XImage *img;
	struct px *px;
	short *x0, *nx;
	XPoint stars[NSTARS], orbit_pts[MAXSAT * ORBIT_PTS], back_pts[MAXSAT * ORBIT_PTS];
	int nstars, nstars2, norbit, nback;
};

static void earth_info(char (*l)[INFO_LEN]);
static void mars_info(char (*l)[INFO_LEN]);

static struct body bodies[2] = {
	[EARTH] = { "orbit: earth", earth_sats, 5, 120, -23.4 * DEG, 18 * DEG,
		    6371, 398600.4, 0x1a9cb4, earth_info },
	[MARS]  = { "orbit: mars", mars_sats, 5, 123, -25.2 * DEG, 14 * DEG,
		    3389.5, 42828.4, 0x9a5a3c, mars_info },
};

static struct {
	unsigned long bg, star, star2, orbit, orbit_back, trail[NTRAIL];
	unsigned long body, body_dim, wing, wing_dim, rock, rock_dim, label, rule, text;
} C;

static void to_view(const struct body *b, const double e[3], double v[3])
{
	double y = e[1] * b->cp - e[2] * b->sp;

	v[2] = e[1] * b->sp + e[2] * b->cp;
	v[0] = e[0] * b->ct - y * b->st;
	v[1] = e[0] * b->st + y * b->ct;
}

static void to_body(const struct body *b, const double v[3], double e[3])
{
	double y = -v[0] * b->st + v[1] * b->ct;

	e[0] = v[0] * b->ct + v[1] * b->st;
	e[1] = y * b->cp + v[2] * b->sp;
	e[2] = -y * b->sp + v[2] * b->cp;
}

/* Orbits are fixed in space; only the ground below them turns. */
static void orbit_point(const struct sat *s, double u, double e[3])
{
	double x = s->r * sin(u), z = s->r * cos(u);
	double y = -z * sin(s->incl);

	z *= cos(s->incl);
	e[0] = x * cos(s->node) + z * sin(s->node);
	e[1] = y;
	e[2] = -x * sin(s->node) + z * cos(s->node);
}

static double angle(const struct sat *s, double t)
{
	return s->phase + 2 * PI * t / (16 * pow(s->r, 1.5));
}

static int hidden(const double v[3])
{
	return v[2] < 0 && v[0] * v[0] + v[1] * v[1] < 1;
}

static void update_sats(struct body *b, double t)
{
	for (int i = 0; i < b->nsat; i++) {
		struct sat *s = &b->sats[i];
		double e[3];

		orbit_point(s, angle(s, t), e);
		to_view(b, e, s->v);
	}
}

static int in_view(const struct body *b)
{
	int n = 0;

	for (int i = 0; i < b->nsat; i++)
		n += !hidden(b->sats[i].v);
	return n;
}

static void earth_info(char (*l)[INFO_LEN])
{
	static const char *phase[] = {
		"new", "waxing crescent", "first quarter", "waxing gibbous",
		"full", "waning gibbous", "last quarter", "waning crescent",
	};
	const struct astro *a = &astro;
	double x = a->xray, m = pow(10, x - floor(x));
	char cls = x < -7 ? 'A' : x < -6 ? 'B' : x < -5 ? 'C' : x < -4 ? 'M' : 'X';
	char gmst[16];

	fmt_hms(gmst, sizeof gmst, a->gmst);
	snprintf(l[0], INFO_LEN, "JD %.5f  GMST %s", a->jd, gmst);
	snprintf(l[1], INFO_LEN, "SUN dec %+.2f\xb0  sub %05.1f\xb0%c", a->sun_dec,
		 fabs(a->sun_lon), a->sun_lon < 0 ? 'W' : 'E');
	snprintf(l[2], INFO_LEN, "MOON %s %.0f%%",
		 phase[(int)(a->moon_age / 29.530588853 * 8 + 0.5) % 8], a->moon_illum * 100);
	snprintf(l[3], INFO_LEN, "Kp %.1f  wind %.0fkm/s  Bz %+.1fnT", a->kp, a->wind, a->bz);
	snprintf(l[4], INFO_LEN, "F10.7 %.0fsfu  X-ray %c%.1f", a->f107, cls, m);
}

static void mars_info(char (*l)[INFO_LEN])
{
	static const char *season[] = { "N spring", "N summer", "N autumn", "N winter" };
	const struct astro *a = &astro;
	char mtc[16], lmst[16];
	double air = -48 + 32 * cos(2 * PI * (a->lmst - 14.5) / 24);
	double pa = 690 + 70 * sin((a->ls - 160) * DEG) + 8 * cos(2 * PI * (a->lmst - 4) / 24);
	int lt = a->owlt;

	fmt_hms(mtc, sizeof mtc, a->mtc);
	fmt_hms(lmst, sizeof lmst, a->lmst);
	lmst[5] = '\0';
	snprintf(l[0], INFO_LEN, "MSD %.5f  MTC %s", a->msd, mtc);
	snprintf(l[1], INFO_LEN, "Ls %.1f\xb0  MY %d  %s", a->ls, a->my, season[(int)(a->ls / 90) % 4]);
	snprintf(l[2], INFO_LEN, "JEZERO sol %d  LMST %s", a->sol, lmst);
	snprintf(l[3], INFO_LEN, "AIR %.0f\xb0" "C  %.0fPa  tau %.2f", air, pa, a->tau);
	snprintf(l[4], INFO_LEN, "EARTH %.3f AU  OWLT %dm%02ds", a->mars_au, lt / 60, lt % 60);
}

static void add_grid(unsigned char *map, int bit)
{
	for (int y = 0; y < MH; y++) {
		double lat = 90 - (y + 0.5) * 180 / MH;
		int on = fabs(remainder(lat, 30)) < 90.0 / MH;

		if (fabs(lat) > 80)
			continue;
		for (int x = 0; x < MW; x++) {
			double lon = (x + 0.5) * 360 / MW - 180;

			if (on || fabs(remainder(lon, 30)) < 180.0 / MW)
				map[y * MW + x] |= bit;
		}
	}
}

static void set_kind(struct ss *s, struct body *b, int k, unsigned int dark, unsigned int lit)
{
	for (int i = 0; i < NSHADE; i++)
		b->pal[k][i] = ss_mix(s, dark, lit, (double)i / (NSHADE - 1));
}

static unsigned int blend(unsigned int a, unsigned int b, double t)
{
	unsigned int c = 0;

	for (int sh = 0; sh <= 16; sh += 8)
		c |= (unsigned int)((a >> sh & 0xff) * (1 - t) + (b >> sh & 0xff) * t + 0.5) << sh;
	return c;
}

static void init_body(struct ss *s, struct body *b)
{
	b->sp = sin(b->pitch);
	b->cp = cos(b->pitch);
	b->st = sin(b->tilt);
	b->ct = cos(b->tilt);
	for (int i = 0; i < NRIM; i++)
		b->rim[i] = ss_mix(s, 0x04090b, b->rim_rgb, pow((i + 1.0) / NRIM, 2));
	for (int i = 0; i < NSTARS; i++) {
		b->star_pos[i][0] = rndf();
		b->star_pos[i][1] = rndf();
	}
}

void planet_init(struct ss *s)
{
	struct body *e = &bodies[EARTH], *m = &bodies[MARS];

	land_rasterize(e->map, MW, MH);
	add_grid(e->map, 2);
	set_kind(s, e, 0, 0x03090b, 0x0f3d4a);		/* sea */
	set_kind(s, e, 1, 0x0a262c, 0x25d4ec);		/* land */
	set_kind(s, e, 2, 0x072128, 0x1d6878);		/* grid over sea */
	memcpy(e->pal[3], e->pal[1], sizeof e->pal[1]);

	/* Rust and ochre, with the grid tinted toward the theme's teal. */
	mars_map(m->map, MW, MH);
	add_grid(m->map, 8);
	for (int k = 0; k < 8; k++) {
		unsigned int lit = k == 7 ? 0xeadfd6 : blend(0x4a2416, 0xd9a070, k / 6.0);
		unsigned int dark = blend(0x030303, lit, 0.07);

		set_kind(s, m, k, dark, lit);
		set_kind(s, m, k + 8, blend(dark, 0x0a2a30, 0.6), blend(lit, 0x3fb7c8, 0.3));
	}

	init_body(s, e);
	init_body(s, m);

	for (int i = 0; i < NTRAIL; i++)
		C.trail[i] = ss_mix(s, 0x00e5ff, 0x04090b, (i + 1.0) / (NTRAIL + 1));
	C.bg = ss_color(s, 0x04090b);
	C.star = ss_color(s, 0x2a4950);
	C.star2 = ss_color(s, 0x6f9aa3);
	C.orbit = ss_color(s, 0x1f6573);
	C.orbit_back = ss_color(s, 0x11303a);
	C.body = ss_color(s, 0xe6fcff);
	C.body_dim = ss_color(s, 0x4d7680);
	C.wing = ss_color(s, 0x00e5ff);
	C.wing_dim = ss_color(s, 0x1d5866);
	C.rock = ss_color(s, 0xa89a8c);
	C.rock_dim = ss_color(s, 0x4a443e);
	C.label = ss_color(s, 0x4fa9b8);
	C.rule = ss_color(s, 0x1d3a42);
	C.text = ss_color(s, 0x7fb3bd);

	for (int i = 0; i < 2; i++)
		update_sats(&bodies[i], 0);
}

static void build_disc(struct ss *s, struct body *b)
{
	static const double L[3] = { -0.62, 0.36, 0.70 };	/* sun, upper left */
	int rim = b->R / 16 + 2, x, y;
	struct px *p;

	b->d = 2 * (b->R + rim);
	b->img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, NULL, b->d, b->d, 32, 0);
	b->img->data = malloc((size_t)b->img->bytes_per_line * b->d);
	b->px = malloc(sizeof *b->px * b->d * b->d);
	b->x0 = malloc(sizeof *b->x0 * b->d);
	b->nx = malloc(sizeof *b->nx * b->d);
	p = b->px;

	for (y = 0; y < b->d; y++) {
		double vy = (b->d / 2.0 - y - 0.5) / b->R;

		b->x0[y] = 0;
		b->nx[y] = 0;
		for (x = 0; x < b->d; x++) {
			double vx = (x + 0.5 - b->d / 2.0) / b->R;
			double q = vx * vx + vy * vy;

			if (q <= 1) {
				double v[3] = { vx, vy, sqrt(1 - q) }, e[3];
				double l = v[0] * L[0] + v[1] * L[1] + v[2] * L[2];
				double t = (l + 0.18) / 1.05, lat, lon;

				if (!b->nx[y])
					b->x0[y] = x;
				b->nx[y]++;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
				to_body(b, v, e);
				lat = (0.5 - asin(e[1]) / PI) * MH;
				lon = (atan2(e[0], e[2]) / (2 * PI) + 0.5) * MW * 64;
				p->lat = lat < 0 ? 0 : lat > MH - 1 ? MH - 1 : lat;
				p->lon = (unsigned int)lon & (MW * 64 - 1);
				p->shade = t * (NSHADE - 1) + 0.5;
				p++;
			} else {
				double k = (sqrt(q) - 1) * b->R / rim;

				XPutPixel(b->img, x, y, k < 1 ? b->rim[(int)((1 - k) * (NRIM - 1) + 0.5)] : C.bg);
			}
		}
	}
	b->px = realloc(b->px, sizeof *b->px * (p - b->px));
}

int planet_height(struct ss *s, int w)
{
	return wm_title_h(s) + w + INFO_LINES * wm_line_h(s) + 10;
}

void planet_resize(struct ss *s, int which, struct panel *p, int w)
{
	struct body *b = &bodies[which];
	int i, k, n;

	planet_free(s, which);
	if (p->pm)
		XFreePixmap(s->dpy, p->pm);
	p->w = w;
	p->h = planet_height(s, w);
	p->pm = XCreatePixmap(s->dpy, s->win, p->w, p->h, s->depth);

	b->side = w;
	b->tb = wm_title_h(s);
	b->R = w * 0.25;
	b->cx = w / 2;
	b->cy = b->tb + w / 2;
	build_disc(s, b);

	/* Stars stay clear of the globe; every fourth one is brighter. */
	b->nstars = b->nstars2 = 0;
	for (i = 0; i < NSTARS; i++) {
		int x = b->star_pos[i][0] * w, y = b->tb + b->star_pos[i][1] * w;

		if (hypot(x - b->cx, y - b->cy) < b->d / 2.0 + 2)
			continue;
		if (i % 4 == 0)
			b->stars[NSTARS - 1 - b->nstars2++] = (XPoint){ x, y };
		else
			b->stars[b->nstars++] = (XPoint){ x, y };
	}

	b->norbit = b->nback = 0;
	for (k = 0; k < b->nsat; k++) {
		for (n = 0; n < ORBIT_PTS; n++) {
			double e[3], v[3];
			XPoint pt;

			orbit_point(&b->sats[k], 2 * PI * n / ORBIT_PTS, e);
			to_view(b, e, v);
			pt = (XPoint){ b->cx + v[0] * b->R, b->cy - v[1] * b->R };
			if (v[2] >= 0)
				b->orbit_pts[b->norbit++] = pt;
			else if (!hidden(v))
				b->back_pts[b->nback++] = pt;
		}
	}
}

static void render(struct body *b)
{
	unsigned int off = (1 - fmod(b->rot / (2 * PI), 1.0)) * MW * 64;
	const struct px *p = b->px;
	int one = 1, native = *(char *)&one ? LSBFirst : MSBFirst;
	int fast = b->img->bits_per_pixel == 32 && b->img->byte_order == native;

	for (int y = 0; y < b->d; y++) {
		uint32_t *row = (uint32_t *)(b->img->data + y * b->img->bytes_per_line);

		for (int k = 0; k < b->nx[y]; k++, p++) {
			unsigned int mx = ((p->lon + off) >> 6) & (MW - 1);
			unsigned long c = b->pal[b->map[p->lat * MW + mx]][p->shade];

			if (fast)
				row[b->x0[y] + k] = c;
			else
				XPutPixel(b->img, b->x0[y] + k, y, c);
		}
	}
}

static void draw_sat(struct ss *s, Pixmap pm, const struct sat *st, int x, int y)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;
	int front = st->v[2] >= 0;
	const char *label = st->moon ? st->name : st->id;

	if (st->moon) {
		int r = st->r > 1.7 ? 2 : 3;

		XSetForeground(dpy, gc, front ? C.rock : C.rock_dim);
		XFillArc(dpy, pm, gc, x - r - 1, y - r, 2 * r + 2, 2 * r, 0, 360 * 64);
	} else {
		XSetForeground(dpy, gc, front ? C.wing : C.wing_dim);
		XFillRectangle(dpy, pm, gc, x - 8, y - 1, 5, 3);
		XFillRectangle(dpy, pm, gc, x + 4, y - 1, 5, 3);
		XSetForeground(dpy, gc, front ? C.body : C.body_dim);
		XFillRectangle(dpy, pm, gc, x - 2, y - 2, 5, 5);
	}
	if (front) {
		XSetForeground(dpy, gc, C.label);
		XDrawString(dpy, pm, gc, x + 11, y - 4, label, strlen(label));
	}
}

void planet_draw(struct ss *s, int which, struct panel *p, double t)
{
	struct body *b = &bodies[which];
	Display *dpy = s->dpy;
	GC gc = s->gc;
	char lines[INFO_LINES][INFO_LEN], right[32];
	int y, lh = wm_line_h(s);

	b->rot = 2 * PI * t / b->day;
	update_sats(b, t);
	render(b);

	XSetForeground(dpy, gc, C.bg);
	XFillRectangle(dpy, p->pm, gc, 0, 0, p->w, p->h);
	XPutImage(dpy, p->pm, gc, b->img, 0, 0, b->cx - b->d / 2, b->cy - b->d / 2, b->d, b->d);
	XSetForeground(dpy, gc, C.star);
	XDrawPoints(dpy, p->pm, gc, b->stars, b->nstars, CoordModeOrigin);
	XSetForeground(dpy, gc, C.star2);
	XDrawPoints(dpy, p->pm, gc, b->stars + NSTARS - b->nstars2, b->nstars2, CoordModeOrigin);
	XSetForeground(dpy, gc, C.orbit_back);
	XDrawPoints(dpy, p->pm, gc, b->back_pts, b->nback, CoordModeOrigin);
	XSetForeground(dpy, gc, C.orbit);
	XDrawPoints(dpy, p->pm, gc, b->orbit_pts, b->norbit, CoordModeOrigin);

	for (int i = 0; i < b->nsat; i++) {
		struct sat *st = &b->sats[i];
		double u = angle(st, t), e[3], v[3];
		int px = b->cx + st->v[0] * b->R, py = b->cy - st->v[1] * b->R;

		for (int k = 0; k < NTRAIL && !st->moon; k++) {
			int qx, qy;

			orbit_point(st, u - (k + 1) * 0.025, e);
			to_view(b, e, v);
			qx = b->cx + v[0] * b->R;
			qy = b->cy - v[1] * b->R;
			if (!hidden(v)) {
				XSetForeground(dpy, gc, C.trail[k]);
				XDrawLine(dpy, p->pm, gc, px, py, qx, qy);
			}
			px = qx;
			py = qy;
		}
		if (!hidden(st->v))
			draw_sat(s, p->pm, st, b->cx + st->v[0] * b->R, b->cy - st->v[1] * b->R);
	}

	y = b->tb + b->side;
	XSetForeground(dpy, gc, C.rule);
	XFillRectangle(dpy, p->pm, gc, 0, y, p->w, 1);
	XSetForeground(dpy, gc, C.text);
	b->info(lines);
	for (int i = 0; i < INFO_LINES; i++)
		XDrawString(dpy, p->pm, gc, 10, y + 5 + s->font->ascent + i * lh,
			    lines[i], strlen(lines[i]));

	snprintf(right, sizeof right, "LOCK %d/%d", in_view(b), b->nsat);
	wm_frame(s, p, b->title, right);
}

/*
 * Where craft i is over the ground at time t, in degrees, on the same clock
 * the windows use. Returns its id, or NULL past the last one.
 */
const char *planet_subpoint(int which, int i, double t, double *lat, double *lon)
{
	const struct body *b = &bodies[which];
	const struct sat *s = &b->sats[i];
	double e[3];

	if (i >= b->nsat)
		return NULL;
	orbit_point(s, angle(s, t), e);
	*lat = asin(e[1] / s->r) / DEG;
	*lon = remainder(atan2(e[0], e[2]) - 2 * PI * t / b->day, 2 * PI) / DEG;
	return s->id;
}

/*
 * One line of telemetry for the terminal, for the craft's position at time
 * t on the same clock the windows use; returns 1 if it is in view.
 */
int planet_telemetry(int which, double t, char *buf, int n, int i)
{
	const struct body *b = &bodies[which];
	const struct sat *s = &b->sats[i % b->nsat];
	double e[3], v[3], lon;
	int lock;

	orbit_point(s, angle(s, t), e);
	to_view(b, e, v);
	lock = !hidden(v);
	lon = remainder(atan2(e[0], e[2]) - 2 * PI * t / b->day, 2 * PI);
	snprintf(buf, n, "%-5s %-9s %+8.3f %+9.3f %8.1f %8.3f   %s",
		 s->id, s->name, asin(e[1] / s->r) / DEG, lon / DEG, (s->r - 1) * b->radius,
		 sqrt(b->gm / (s->r * b->radius)), lock ? "LOCK" : "LOS");
	return lock;
}

void planet_free(struct ss *s, int which)
{
	struct body *b = &bodies[which];

	(void)s;
	if (b->img)
		XDestroyImage(b->img);
	free(b->px);
	free(b->x0);
	free(b->nx);
	b->img = NULL;
	b->px = NULL;
	b->x0 = b->nx = NULL;
}
