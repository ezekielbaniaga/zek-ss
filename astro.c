/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <math.h>
#include <stdio.h>
#include "ss.h"

struct astro astro;

#define TT_UTC (69.184 / 86400)		/* TT - UTC, valid while TAI - UTC = 37 s */
#define LANDING 2459264.37153		/* Perseverance touchdown, JD (UTC) */
#define JEZERO_LON 77.45

static double wrap(double x, double m)
{
	x = fmod(x, m);
	return x < 0 ? x + m : x;
}

static double sol_date(double jd)
{
	return (jd + TT_UTC - 2405522.0028779) / 1.0274912517;
}

/* Heliocentric x, y (AU) from mean orbital elements; inclination ignored. */
static void helio(double T, double a, double e, double L0, double L1,
		  double w0, double w1, double *x, double *y)
{
	double w = (w0 + w1 * T) * DEG, M = (L0 + L1 * T) * DEG - w, E = M;
	double px, py;

	for (int i = 0; i < 6; i++)
		E -= (E - e * sin(E) - M) / (1 - e * cos(E));
	px = a * (cos(E) - e);
	py = a * sqrt(1 - e * e) * sin(E);
	*x = px * cos(w) - py * sin(w);
	*y = px * sin(w) + py * cos(w);
}

/* Random walk that stays inside [lo, hi] and drifts back toward the middle. */
static double wander(double v, double lo, double hi, double step)
{
	v += (rndf() - 0.5) * step + ((lo + hi) / 2 - v) * 0.002;
	return v < lo ? lo : v > hi ? hi : v;
}

void astro_update(double now)
{
	struct astro *a = &astro;
	double d, T, l, g, lam, eps, M, eoc, ex, ey, mx, my;

	a->now = now;
	a->jd = now / 86400 + 2440587.5;
	d = a->jd - 2451545.0;
	a->gmst = wrap(18.697374558 + 24.06570982441908 * d, 24);

	/* Low-precision Sun, good to about a hundredth of a degree. */
	l = 280.460 + 0.9856474 * d;
	g = (357.528 + 0.9856003 * d) * DEG;
	lam = (l + 1.915 * sin(g) + 0.020 * sin(2 * g)) * DEG;
	eps = (23.439 - 0.0000004 * d) * DEG;
	a->sun_dec = asin(sin(eps) * sin(lam)) / DEG;
	a->sun_lon = remainder(atan2(cos(eps) * sin(lam), cos(lam)) / DEG - a->gmst * 15, 360);

	a->moon_age = wrap(a->jd - 2451550.1, 29.530588853);
	a->moon_illum = (1 - cos(2 * PI * a->moon_age / 29.530588853)) / 2;

	/* Mars clock and season, after Allison and McEwen (2000). */
	d = a->jd + TT_UTC - 2451545.0;
	M = (19.3871 + 0.52402073 * d) * DEG;
	eoc = (10.691 + 3e-7 * d) * sin(M) + 0.623 * sin(2 * M) + 0.050 * sin(3 * M) +
	      0.005 * sin(4 * M) + 0.0005 * sin(5 * M);
	a->ls = wrap(270.3871 + 0.524038496 * d + eoc, 360);
	a->msd = sol_date(a->jd);
	a->mtc = wrap(a->msd, 1) * 24;
	a->lmst = wrap(a->mtc + JEZERO_LON / 15, 24);
	a->sol = floor(a->msd + JEZERO_LON / 360) - floor(sol_date(LANDING) + JEZERO_LON / 360);
	a->my = 1 + floor((a->jd - 2435208.5) / 686.973);

	T = (a->jd - 2451545.0) / 36525;
	helio(T, 1.00000261, 0.01671123, 100.46457166, 35999.37244981,
	      102.93768193, 0.32327364, &ex, &ey);
	helio(T, 1.52371034, 0.09339410, -4.55343205, 19140.30268499,
	      -23.94362959, 0.44441088, &mx, &my);
	a->mars_au = hypot(mx - ex, my - ey);
	a->owlt = a->mars_au * 499.004784;

	if (a->wind == 0) {
		a->kp = 1 + rndf() * 2;
		a->wind = 350 + rndf() * 150;
		a->density = 3 + rndf() * 4;
		a->bz = (rndf() - 0.5) * 6;
		a->f107 = 120 + rndf() * 50;
		a->xray = -6.8 + rndf();
		a->tau = 0.45 + rndf() * 0.3;
	}
	a->kp = wander(a->kp, 0.3, 5.7, 0.12);
	a->wind = wander(a->wind, 280, 680, 6);
	a->density = wander(a->density, 0.8, 18, 0.3);
	a->bz = wander(a->bz, -12, 9, 0.5);
	a->f107 = wander(a->f107, 75, 230, 0.4);
	a->xray = wander(a->xray, -7.9, -4.6, 0.05);
	a->tau = wander(a->tau, 0.3, 1.2, 0.004);
}

void fmt_hms(char *buf, int n, double hours)
{
	int s = (int)(wrap(hours, 24) * 3600);

	snprintf(buf, n, "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
}
