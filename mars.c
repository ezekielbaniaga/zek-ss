/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <math.h>
#include "ss.h"

/*
 * A Mars albedo map made from noise plus the large dark and bright regions
 * people know from telescope views. Values 0-6 are terrain from dark to
 * bright, 7 is polar ice.
 */
static const struct {
	float lon, lat, rx, ry, k;	/* centre, radii (deg), darkening */
} regions[] = {
	{   70,  10, 12, 22,  0.45 },	/* Syrtis Major */
	{  -30,  46, 34, 11,  0.40 },	/* Acidalia Planitia */
	{   10,  -8, 38,  7,  0.35 },	/* Sinus Sabaeus and Meridiani */
	{  -40, -22, 24, 10,  0.35 },	/* Mare Erythraeum */
	{  150, -22, 45, 11,  0.35 },	/* Mare Cimmerium */
	{  105, -12, 16,  9,  0.30 },	/* Mare Tyrrhenum */
	{  118,  47, 28,  9,  0.20 },	/* Utopia Planitia */
	{  -88, -26,  8,  6,  0.35 },	/* Solis Lacus */
	{  -75,  -8, 32,  2.5, 0.35 },	/* Valles Marineris */
	{ -134,  18,  4,  4,  0.30 },	/* Olympus Mons */
	{ -113,   1,  3, 12,  0.20 },	/* Tharsis Montes */
	{   70, -42, 18, 12, -0.45 },	/* Hellas */
	{  -42, -50, 10,  7, -0.30 },	/* Argyre */
	{  145,  25, 18,  9, -0.15 },	/* Elysium */
};

#define NREGIONS (int)(sizeof regions / sizeof regions[0])

static double hash(int x, int y)
{
	unsigned int h = x * 374761393u + y * 668265263u;

	h = (h ^ (h >> 13)) * 1274126177u;
	return ((h ^ (h >> 16)) & 0xffff) / 65535.0;
}

/* Value noise that wraps around every `period` cells in x. */
static double noise(double x, double y, int period)
{
	int ix = floor(x), iy = floor(y);
	double fx = x - ix, fy = y - iy, a, b, c, d;
	int x0 = (ix % period + period) % period, x1 = (x0 + 1) % period;

	fx = fx * fx * (3 - 2 * fx);
	fy = fy * fy * (3 - 2 * fy);
	a = hash(x0, iy);
	b = hash(x1, iy);
	c = hash(x0, iy + 1);
	d = hash(x1, iy + 1);
	return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}

static double fbm(double u, double v)
{
	double sum = 0, amp = 0.5;

	for (int o = 0; o < 5; o++) {
		int cells = 8 << o;

		sum += amp * noise(u * cells, v * cells, cells);
		amp /= 2;
	}
	return sum / 0.97;
}

void mars_map(unsigned char *map, int w, int h)
{
	for (int y = 0; y < h; y++) {
		double lat = 90 - (y + 0.5) * 180 / h;
		double v = (90 - lat) / 360;

		for (int x = 0; x < w; x++) {
			double lon = (x + 0.5) * 360 / w - 180, u = x / (double)w;
			double a = 0.62 + (fbm(u, v) - 0.5) * 0.6;
			double ragged = 0.6 + 0.8 * noise(u * 32 + 7, v * 32, 32);
			int k;

			for (int i = 0; i < NREGIONS; i++) {
				double dx = remainder(lon - regions[i].lon, 360) *
					    cos(lat * DEG) / regions[i].rx;
				double dy = (lat - regions[i].lat) / regions[i].ry;

				a -= regions[i].k * exp(-(dx * dx + dy * dy)) * ragged;
			}
			k = a * 7;
			k = k < 0 ? 0 : k > 6 ? 6 : k;
			if (lat > 79 + 6 * (noise(u * 16, v * 16, 16) - 0.5) ||
			    lat < -83 + 4 * (noise(u * 16 + 3, v * 16, 16) - 0.5))
				k = 7;
			map[y * w + x] = k;
		}
	}
}
