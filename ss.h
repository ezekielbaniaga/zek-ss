/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#ifndef SS_H
#define SS_H

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#define PI 3.14159265358979323846
#define DEG (PI / 180)
#define FPS 30

struct ss {
	Display *dpy;
	Window win;
	Visual *visual;
	Colormap cmap;
	int depth;
	int w, h;
	GC gc;
	XFontStruct *font, *small, *bold;
};

/* A floating window drawn over the terminal. */
struct panel {
	Pixmap pm;
	int w, h;
	int x, y;		/* where it is on screen now */
	int sx, sy, dx, dy;	/* glide start and destination */
	int focused;
};

/* Sky and clock values, recomputed once a second. */
struct astro {
	double now, jd, gmst;		/* gmst in hours */
	double sun_dec, sun_lon;	/* subsolar point, degrees */
	double moon_age, moon_illum;
	double msd, mtc, ls, lmst;	/* Mars sol date, Mars time, season, Jezero time */
	int my, sol;			/* Mars year, Perseverance sol */
	double mars_au, owlt;		/* Earth-Mars distance, one-way light time (s) */
	/* made-up space weather that wanders slowly */
	double kp, wind, density, bz, f107, xray, tau;
};

/* Real readings from the machine, refreshed once a second. */
struct host {
	double uptime, load[3], mem_used, mem_total, temp;
	int running, procs;
	char temp_label[8], kernel[65];
};

extern struct astro astro;
extern struct host host;

/* main.c */
unsigned int rnd(void);
double rndf(void);
unsigned long ss_color(struct ss *s, unsigned int rgb);
unsigned long ss_mix(struct ss *s, unsigned int a, unsigned int b, double t);

/* astro.c */
void astro_update(double now);
void fmt_hms(char *buf, int n, double hours);

/* host.c */
void host_update(void);

/* land.c, mars.c */
void land_rasterize(unsigned char *map, int w, int h);
void mars_map(unsigned char *map, int w, int h);

/* term.c */
void term_init(struct ss *s);
void term_resize(struct ss *s);
void term_step(struct ss *s, double t, Region changed);
void term_shuffle(double t);
int term_monitor(int *l, int *r);
Pixmap term_pixmap(void);
void term_free(struct ss *s);

/* wm.c */
void wm_init(struct ss *s);
void wm_resize(struct ss *s);
void wm_draw(struct ss *s, double t, Region dirty, int exposed);
int wm_title_h(struct ss *s);
int wm_line_h(struct ss *s);
void wm_frame(struct ss *s, struct panel *p, const char *title, const char *right);
void wm_free(struct ss *s);

/* planet.c */
enum { EARTH, MARS };
void planet_init(struct ss *s);
int planet_height(struct ss *s, int w);
void planet_resize(struct ss *s, int body, struct panel *p, int w);
void planet_draw(struct ss *s, int body, struct panel *p, double t);
int planet_telemetry(int body, double t, char *buf, int n, int i);
const char *planet_subpoint(int body, int i, double t, double *lat, double *lon);
void planet_free(struct ss *s, int body);

/* watch.c */
void watch_init(struct ss *s);
int watch_height(struct ss *s, int w);
void watch_resize(struct ss *s, struct panel *p, int w);
int watch_draw(struct ss *s, struct panel *p, int force);
void watch_free(struct ss *s, struct panel *p);

/* map.c */
void map_init(struct ss *s);
int map_height(struct ss *s, int w);
void map_resize(struct ss *s, struct panel *p, int w);
int map_draw(struct ss *s, struct panel *p, double t, int force);
void map_free(struct ss *s, struct panel *p);

/* mon.c */
void mon_init(struct ss *s);
void mon_draw(struct ss *s, Drawable d, int x, int y, int w, int h);

#endif
