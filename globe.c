#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

#define MW 512			/* land map size, equirectangular */
#define MH 256
#define NSHADE 32
#define NRIM 8
#define NTRAIL 14
#define NSTARS 120
#define ORBIT_PTS 180
#define DAY 120.0		/* seconds per rotation */
#define DEG (PI / 180)

struct sat {
	const char *id, *name;
	double r, incl, node, phase;
	double v[3];		/* view space, in earth radii */
	double lat, lon;
};

static struct sat sats[] = {
	{ "ZK-1", "AURORA",   1.30, 51.6 * DEG,  20 * DEG, 0.0, { 0 }, 0, 0 },
	{ "ZK-2", "POLARIS",  1.45, 97.8 * DEG, 110 * DEG, 2.1, { 0 }, 0, 0 },
	{ "ZK-3", "KESTREL",  1.60, 28.5 * DEG, 250 * DEG, 4.0, { 0 }, 0, 0 },
	{ "ZK-4", "MERIDIAN", 1.72, 63.4 * DEG, 320 * DEG, 1.0, { 0 }, 0, 0 },
	{ "ZK-5", "HALCYON",  1.84,  4.0 * DEG,   0 * DEG, 3.3, { 0 }, 0, 0 },
};

#define NSAT (int)(sizeof sats / sizeof sats[0])

/* One disc pixel: where it lands on the map before rotation, and its light. */
struct px {
	unsigned short lon;	/* map x, 1/64 pixel units */
	unsigned char lat, shade;
};

static struct {
	unsigned char map[MW * MH];
	unsigned long pal[4][NSHADE];	/* indexed by map value: sea, land, grid, land */
	unsigned long rim[NRIM], trail[NTRAIL];
	unsigned long bg, star, star2, orbit, orbit_back, body, body_dim, wing, wing_dim;
	unsigned long label, border, title_bg, title_fg, status_fg, rule;
	double sp, cp, st, ct;		/* axis pitch and tilt */
	float star_pos[NSTARS][2];

	Pixmap pm;
	XRectangle r;
	int side, tb, cx, cy, R, d;
	XImage *img;
	struct px *px;
	short *x0, *nx;
	XPoint stars[NSTARS], orbit_pts[NSAT * ORBIT_PTS], back_pts[NSAT * ORBIT_PTS];
	int nstars, nstars2, norbit, nback;
	double rot;
} G;

static void to_view(const double e[3], double v[3])
{
	double y = e[1] * G.cp - e[2] * G.sp;

	v[2] = e[1] * G.sp + e[2] * G.cp;
	v[0] = e[0] * G.ct - y * G.st;
	v[1] = e[0] * G.st + y * G.ct;
}

static void to_earth(const double v[3], double e[3])
{
	double y = -v[0] * G.st + v[1] * G.ct;

	e[0] = v[0] * G.ct + v[1] * G.st;
	e[1] = y * G.cp + v[2] * G.sp;
	e[2] = -y * G.sp + v[2] * G.cp;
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

static double period(const struct sat *s)
{
	return 16 * pow(s->r, 1.5);
}

static double angle(const struct sat *s, double t)
{
	return s->phase + 2 * PI * t / period(s);
}

static int hidden(const double v[3])
{
	return v[2] < 0 && v[0] * v[0] + v[1] * v[1] < 1;
}

static void update_sats(double t)
{
	for (int i = 0; i < NSAT; i++) {
		struct sat *s = &sats[i];
		double e[3];

		orbit_point(s, angle(s, t), e);
		to_view(e, s->v);
		s->lat = asin(e[1] / s->r);
		s->lon = remainder(atan2(e[0], e[2]) - G.rot, 2 * PI);
	}
}

void globe_init(struct ss *s)
{
	static const unsigned int shade[3][2] = {
		{ 0x03090b, 0x0f3d4a },		/* sea */
		{ 0x0a262c, 0x25d4ec },		/* land */
		{ 0x072128, 0x1d6878 },		/* grid lines over sea */
	};
	int i, x, y;

	G.sp = sin(18 * DEG);
	G.cp = cos(18 * DEG);
	G.st = sin(-23.4 * DEG);
	G.ct = cos(-23.4 * DEG);

	land_rasterize(G.map, MW, MH);
	for (y = 0; y < MH; y++) {
		double lat = 90 - (y + 0.5) * 180 / MH;
		int on = fabs(remainder(lat, 30)) < 90.0 / MH && fabs(lat) < 80;

		for (x = 0; x < MW; x++) {
			double lon = (x + 0.5) * 360 / MW - 180;

			if (on || (fabs(remainder(lon, 30)) < 180.0 / MW && fabs(lat) < 80))
				G.map[y * MW + x] |= 2;
		}
	}

	for (i = 0; i < NSHADE; i++) {
		double t = (double)i / (NSHADE - 1);

		G.pal[0][i] = ss_mix(s, shade[0][0], shade[0][1], t);
		G.pal[1][i] = ss_mix(s, shade[1][0], shade[1][1], t);
		G.pal[2][i] = ss_mix(s, shade[2][0], shade[2][1], t);
		G.pal[3][i] = G.pal[1][i];
	}
	for (i = 0; i < NRIM; i++)
		G.rim[i] = ss_mix(s, 0x04090b, 0x1a9cb4, pow((i + 1.0) / NRIM, 2));
	for (i = 0; i < NTRAIL; i++)
		G.trail[i] = ss_mix(s, 0x00e5ff, 0x04090b, (i + 1.0) / (NTRAIL + 1));

	G.bg = ss_color(s, 0x04090b);
	G.star = ss_color(s, 0x2a4950);
	G.star2 = ss_color(s, 0x6f9aa3);
	G.orbit = ss_color(s, 0x1f6573);
	G.orbit_back = ss_color(s, 0x11303a);
	G.body = ss_color(s, 0xe6fcff);
	G.body_dim = ss_color(s, 0x4d7680);
	G.wing = ss_color(s, 0x00e5ff);
	G.wing_dim = ss_color(s, 0x1d5866);
	G.label = ss_color(s, 0x4fa9b8);
	G.border = ss_color(s, 0x00e5ff);
	G.title_bg = ss_color(s, 0x1d3a42);
	G.title_fg = ss_color(s, 0xd8f9ff);
	G.status_fg = ss_color(s, 0x5a8790);
	G.rule = ss_color(s, 0x1d3a42);

	for (i = 0; i < NSTARS; i++) {
		G.star_pos[i][0] = rndf();
		G.star_pos[i][1] = rndf();
	}
	update_sats(0);
}

static void build_disc(struct ss *s)
{
	static const double L[3] = { -0.62, 0.36, 0.70 };	/* sun, upper left */
	int rim = G.R / 16 + 2, x, y;
	struct px *p;

	G.d = 2 * (G.R + rim);
	G.img = XCreateImage(s->dpy, s->visual, s->depth, ZPixmap, 0, NULL,
			     G.d, G.d, 32, 0);
	G.img->data = malloc((size_t)G.img->bytes_per_line * G.d);
	G.px = malloc(sizeof *G.px * G.d * G.d);
	G.x0 = malloc(sizeof *G.x0 * G.d);
	G.nx = malloc(sizeof *G.nx * G.d);
	p = G.px;

	for (y = 0; y < G.d; y++) {
		double vy = (G.d / 2.0 - y - 0.5) / G.R;

		G.x0[y] = 0;
		G.nx[y] = 0;
		for (x = 0; x < G.d; x++) {
			double vx = (x + 0.5 - G.d / 2.0) / G.R;
			double q = vx * vx + vy * vy;

			if (q <= 1) {
				double v[3] = { vx, vy, sqrt(1 - q) }, e[3];
				double l = v[0] * L[0] + v[1] * L[1] + v[2] * L[2];
				double t = (l + 0.18) / 1.05;
				double lat, lon;

				if (!G.nx[y])
					G.x0[y] = x;
				G.nx[y]++;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
				to_earth(v, e);
				lat = (0.5 - asin(e[1]) / PI) * MH;
				lon = (atan2(e[0], e[2]) / (2 * PI) + 0.5) * MW * 64;
				p->lat = lat < 0 ? 0 : lat > MH - 1 ? MH - 1 : lat;
				p->lon = (unsigned)lon & (MW * 64 - 1);
				p->shade = t * (NSHADE - 1) + 0.5;
				p++;
			} else {
				double k = (sqrt(q) - 1) * G.R / rim;
				unsigned long c = G.bg;

				if (k < 1)
					c = G.rim[(int)((1 - k) * (NRIM - 1) + 0.5)];
				XPutPixel(G.img, x, y, c);
			}
		}
	}
	G.px = realloc(G.px, sizeof *G.px * (p - G.px));
}

void globe_layout(struct ss *s)
{
	int fh = s->font->ascent + s->font->descent;
	int i, k, n, ox, oy;

	globe_free(s);

	G.side = (s->w < s->h ? s->w : s->h) / 2;
	if (G.side < 120)
		G.side = 120;
	G.tb = fh + 8;
	G.r.width = G.side;
	G.r.height = G.tb + G.side + fh + 8;
	G.r.x = (s->w - G.r.width) / 2;
	G.r.y = (s->h - G.r.height) / 2;
	G.R = G.side * 0.26;
	G.cx = G.side / 2;
	G.cy = G.tb + G.side / 2;
	G.pm = XCreatePixmap(s->dpy, s->win, G.r.width, G.r.height, s->depth);
	build_disc(s);

	/* Stars stay clear of the globe; every fourth one is brighter. */
	G.nstars = G.nstars2 = 0;
	for (i = 0; i < NSTARS; i++) {
		int x = G.star_pos[i][0] * G.side;
		int y = G.tb + G.star_pos[i][1] * G.side;
		double dx = x - G.cx, dy = y - G.cy;

		if (sqrt(dx * dx + dy * dy) < G.d / 2.0 + 2)
			continue;
		if (i % 4 == 0)
			G.stars[NSTARS - 1 - G.nstars2++] = (XPoint){ x, y };
		else
			G.stars[G.nstars++] = (XPoint){ x, y };
	}

	G.norbit = G.nback = 0;
	for (k = 0; k < NSAT; k++) {
		for (n = 0; n < ORBIT_PTS; n++) {
			double e[3], v[3];

			orbit_point(&sats[k], 2 * PI * n / ORBIT_PTS, e);
			to_view(e, v);
			ox = G.cx + v[0] * G.R;
			oy = G.cy - v[1] * G.R;
			if (v[2] >= 0)
				G.orbit_pts[G.norbit++] = (XPoint){ ox, oy };
			else if (!hidden(v))
				G.back_pts[G.nback++] = (XPoint){ ox, oy };
		}
	}
}

static void render_earth(void)
{
	unsigned int off = (1 - fmod(G.rot / (2 * PI), 1.0)) * MW * 64;
	const struct px *p = G.px;
	int one = 1, native = *(char *)&one ? LSBFirst : MSBFirst;
	int fast = G.img->bits_per_pixel == 32 && G.img->byte_order == native;

	for (int y = 0; y < G.d; y++) {
		uint32_t *row = (uint32_t *)(G.img->data + y * G.img->bytes_per_line);

		for (int k = 0; k < G.nx[y]; k++, p++) {
			unsigned int mx = ((p->lon + off) >> 6) & (MW - 1);
			unsigned long c = G.pal[G.map[p->lat * MW + mx]][p->shade];

			if (fast)
				row[G.x0[y] + k] = c;
			else
				XPutPixel(G.img, G.x0[y] + k, y, c);
		}
	}
}

static void draw_sat(struct ss *s, const struct sat *st, int x, int y)
{
	int front = st->v[2] >= 0;

	XSetForeground(s->dpy, s->gc, front ? G.wing : G.wing_dim);
	XFillRectangle(s->dpy, G.pm, s->gc, x - 8, y - 1, 5, 3);
	XFillRectangle(s->dpy, G.pm, s->gc, x + 4, y - 1, 5, 3);
	XSetForeground(s->dpy, s->gc, front ? G.body : G.body_dim);
	XFillRectangle(s->dpy, G.pm, s->gc, x - 2, y - 2, 5, 5);
	if (front) {
		XSetForeground(s->dpy, s->gc, G.label);
		XDrawString(s->dpy, G.pm, s->gc, x + 11, y - 4, st->id, strlen(st->id));
	}
}

static void draw_text(struct ss *s, int x, int y, const char *str)
{
	XDrawString(s->dpy, G.pm, s->gc, x, y, str, strlen(str));
}

static void draw_chrome(struct ss *s)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;
	int asc = s->font->ascent, w = G.r.width, h = G.r.height;
	int sy = G.tb + G.side, lock = 0;
	char buf[96], clock[16];
	time_t now = time(NULL);
	struct tm tm;

	for (int i = 0; i < NSAT; i++)
		lock += !hidden(sats[i].v);
	gmtime_r(&now, &tm);
	strftime(clock, sizeof clock, "%H:%M:%S", &tm);

	XSetForeground(dpy, gc, G.title_bg);
	XFillRectangle(dpy, G.pm, gc, 0, 0, w, G.tb);
	XSetForeground(dpy, gc, G.title_fg);
	draw_text(s, 10, 4 + asc, "orbit: earth");
	snprintf(buf, sizeof buf, "%d objects", NSAT);
	draw_text(s, w - 10 - XTextWidth(s->font, buf, strlen(buf)), 4 + asc, buf);

	XSetForeground(dpy, gc, G.rule);
	XFillRectangle(dpy, G.pm, gc, 0, sy, w, 1);
	XSetForeground(dpy, gc, G.status_fg);
	snprintf(buf, sizeof buf, "UTC %s   LOCK %d/%d   ROT %05.1f", clock, lock, NSAT,
		 fmod(G.rot / DEG, 360));
	draw_text(s, 10, sy + 4 + asc, buf);

	XSetForeground(dpy, gc, G.border);
	XFillRectangle(dpy, G.pm, gc, 0, 0, w, 2);
	XFillRectangle(dpy, G.pm, gc, 0, h - 2, w, 2);
	XFillRectangle(dpy, G.pm, gc, 0, 0, 2, h);
	XFillRectangle(dpy, G.pm, gc, w - 2, 0, 2, h);
}

Pixmap globe_draw(struct ss *s, double t)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;

	G.rot = 2 * PI * t / DAY;
	update_sats(t);
	render_earth();

	XSetForeground(dpy, gc, G.bg);
	XFillRectangle(dpy, G.pm, gc, 0, 0, G.r.width, G.r.height);
	XPutImage(dpy, G.pm, gc, G.img, 0, 0, G.cx - G.d / 2, G.cy - G.d / 2, G.d, G.d);
	XSetForeground(dpy, gc, G.star);
	XDrawPoints(dpy, G.pm, gc, G.stars, G.nstars, CoordModeOrigin);
	XSetForeground(dpy, gc, G.star2);
	XDrawPoints(dpy, G.pm, gc, G.stars + NSTARS - G.nstars2, G.nstars2, CoordModeOrigin);
	XSetForeground(dpy, gc, G.orbit_back);
	XDrawPoints(dpy, G.pm, gc, G.back_pts, G.nback, CoordModeOrigin);
	XSetForeground(dpy, gc, G.orbit);
	XDrawPoints(dpy, G.pm, gc, G.orbit_pts, G.norbit, CoordModeOrigin);

	for (int i = 0; i < NSAT; i++) {
		struct sat *st = &sats[i];
		double u = angle(st, t), e[3], v[3];
		int px = G.cx + st->v[0] * G.R, py = G.cy - st->v[1] * G.R;

		for (int k = 0; k < NTRAIL; k++) {
			int qx, qy;

			orbit_point(st, u - (k + 1) * 0.025, e);
			to_view(e, v);
			qx = G.cx + v[0] * G.R;
			qy = G.cy - v[1] * G.R;
			if (!hidden(v)) {
				XSetForeground(dpy, gc, G.trail[k]);
				XDrawLine(dpy, G.pm, gc, px, py, qx, qy);
			}
			px = qx;
			py = qy;
		}
		if (!hidden(st->v))
			draw_sat(s, st, G.cx + st->v[0] * G.R, G.cy - st->v[1] * G.R);
	}

	draw_chrome(s);
	return G.pm;
}

XRectangle globe_rect(void)
{
	return G.r;
}

/* One line of telemetry for the terminal; returns 1 if the satellite is in view. */
int globe_telemetry(char *buf, int n, int i)
{
	const struct sat *s = &sats[i % NSAT];
	int lock = !hidden(s->v);

	snprintf(buf, n, "%-5s %-9s %+8.3f %+9.3f %8.1f %8.3f   %s",
		 s->id, s->name, s->lat / DEG, s->lon / DEG, (s->r - 1) * 6371,
		 sqrt(398600.4 / (s->r * 6371)), lock ? "LOCK" : "LOS");
	return lock;
}

void globe_free(struct ss *s)
{
	if (G.img)
		XDestroyImage(G.img);
	if (G.pm)
		XFreePixmap(s->dpy, G.pm);
	free(G.px);
	free(G.x0);
	free(G.nx);
	G.img = NULL;
	G.pm = 0;
	G.px = NULL;
	G.x0 = G.nx = NULL;
}
