#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

#ifndef LAYOUT_SECS
#define LAYOUT_SECS 60		/* how long the windows and panes stay put */
#endif
#define FOCUS_SECS 23
#define GLIDE 1.6		/* seconds to move to a new layout */
#define STAGGER 0.2		/* each window leaves a little after the last */
#define GAP 12
#define MARGIN 24
#define NC 3		/* the planets and the watch, which the layouts arrange */
#define NP 4		/* and the map, which finds room around them */
#define MAP 3

enum { L_RIGHT, L_LEFT, L_TOP, L_BOTTOM, L_SPLIT, L_SCATTER, NLAYOUTS };

static struct {
	struct panel p[NP];	/* earth, mars, watch, map */
	int order[NP], layout, focus, gliding, reset, map_on;
	double next_layout, next_focus, glide_start;
	unsigned long border, border_dim, title_bg, title_bg_dim, title_fg, title_fg_dim;
} W;

int wm_title_h(struct ss *s)
{
	return s->font->ascent + s->font->descent + 8;
}

int wm_line_h(struct ss *s)
{
	return s->font->ascent + s->font->descent + 3;
}

/* Title bar and border in the style of i3: cyan when focused, teal when not. */
void wm_frame(struct ss *s, struct panel *p, const char *title, const char *right)
{
	Display *dpy = s->dpy;
	GC gc = s->gc;
	int tb = wm_title_h(s), y = 4 + s->font->ascent, n = strlen(right);

	XSetForeground(dpy, gc, p->focused ? W.title_bg : W.title_bg_dim);
	XFillRectangle(dpy, p->pm, gc, 0, 0, p->w, tb);
	XSetForeground(dpy, gc, p->focused ? W.title_fg : W.title_fg_dim);
	XDrawString(dpy, p->pm, gc, 10, y, title, strlen(title));
	XDrawString(dpy, p->pm, gc, p->w - 10 - XTextWidth(s->font, right, n), y, right, n);

	XSetForeground(dpy, gc, p->focused ? W.border : W.border_dim);
	XFillRectangle(dpy, p->pm, gc, 0, 0, p->w, 2);
	XFillRectangle(dpy, p->pm, gc, 0, p->h - 2, p->w, 2);
	XFillRectangle(dpy, p->pm, gc, 0, 0, 2, p->h);
	XFillRectangle(dpy, p->pm, gc, p->w - 2, 0, 2, p->h);
}

void wm_init(struct ss *s)
{
	W.border = ss_color(s, 0x00e5ff);
	W.border_dim = ss_color(s, 0x1d3a42);
	W.title_bg = ss_color(s, 0x1d3a42);
	W.title_bg_dim = ss_color(s, 0x0c181b);
	W.title_fg = ss_color(s, 0xd8f9ff);
	W.title_fg_dim = ss_color(s, 0x5a8790);
	for (int i = 0; i < NP; i++)
		W.order[i] = i;
	W.p[0].focused = 1;
	W.layout = L_RIGHT;
	planet_init(s);
	watch_init(s);
	map_init(s);
}

/* Row layouts and scattering need room for three windows side by side. */
static int wide(struct ss *s)
{
	return NC * W.p[0].w + (NC - 1) * GAP + 2 * MARGIN <= s->w;
}

static int overlap(const struct panel *a, int x, int y, int w, int h)
{
	int ox = (a->dx + a->w + GAP < x + w ? a->dx + a->w + GAP : x + w) - (a->dx > x ? a->dx : x);
	int oy = (a->dy + a->h + GAP < y + h ? a->dy + a->h + GAP : y + h) - (a->dy > y ? a->dy : y);

	return ox > 0 && oy > 0 ? ox * oy : 0;
}

/*
 * The map takes a corner, an edge or the middle, whichever is free; a
 * different one each time if there is a choice.
 */
static void place_map(struct ss *s)
{
	struct panel *m = &W.p[MAP];
	int xs[3] = { MARGIN, (s->w - m->w) / 2, s->w - MARGIN - m->w };
	int ys[3] = { MARGIN, (s->h - m->h) / 2, s->h - MARGIN - m->h };
	int best = -1, best_area = 0, start = rnd() % 9;

	for (int n = 0; n < 9; n++) {
		int c = (start + n * 4) % 9, area = 0;	/* 4 and 9 are coprime: each once */

		for (int i = 0; i < NC; i++)
			area += overlap(&W.p[i], xs[c % 3], ys[c / 3], m->w, m->h);
		if (best < 0 || area < best_area) {
			best = c;
			best_area = area;
		}
	}
	m->dx = xs[best % 3];
	m->dy = ys[best / 3];
}

static void place(struct ss *s, int layout)
{
	struct panel *q[NC];
	int i, x, y, third = s->w / NC;

	for (i = 0; i < NC; i++)
		q[i] = &W.p[W.order[i]];

	switch (layout) {
	case L_RIGHT:
	case L_LEFT:
		/* Stacked in one column, like a vertical split in i3. */
		for (i = 0, y = MARGIN; i < NC; y += q[i]->h + GAP, i++) {
			q[i]->dx = layout == L_LEFT ? MARGIN : s->w - MARGIN - q[i]->w;
			q[i]->dy = y;
		}
		break;
	case L_TOP:
		for (i = NC - 1, x = s->w - MARGIN; i >= 0; i--) {
			x -= q[i]->w;
			q[i]->dx = x;
			q[i]->dy = MARGIN;
			x -= GAP;
		}
		break;
	case L_BOTTOM:
		for (i = 0, x = MARGIN; i < NC; x += q[i]->w + GAP, i++) {
			q[i]->dx = x;
			q[i]->dy = s->h - MARGIN - q[i]->h;
		}
		break;
	case L_SPLIT:
		/* One window on the left, the other two stacked on the right. */
		q[0]->dx = MARGIN;
		q[0]->dy = (s->h - q[0]->h) / 2;
		y = (s->h - q[1]->h - GAP - q[2]->h) / 2;
		for (i = 1; i < NC; y += q[i]->h + GAP, i++) {
			q[i]->dx = s->w - MARGIN - q[i]->w;
			q[i]->dy = y;
		}
		break;
	case L_SCATTER:
		/* Each window somewhere in its own third of the screen. */
		for (i = 0; i < NC; i++) {
			int xs = third - q[i]->w - MARGIN, ys = s->h - 2 * MARGIN - q[i]->h;

			q[i]->dx = i * third + MARGIN / 2 + (xs > 0 ? rnd() % xs : 0);
			q[i]->dy = MARGIN + (ys > 0 ? rnd() % ys : 0);
		}
		break;
	}
	if (W.map_on)
		place_map(s);
}

void wm_resize(struct ss *s)
{
	int fixed = 2 * planet_height(s, 0) + watch_height(s, 0) + (NC - 1) * GAP + 2 * MARGIN;
	int w = (s->h - fixed) / NC;

	/* Sized so the three fit one above the other. */
	if (w > (s->w - 2 * MARGIN) / 2)
		w = (s->w - 2 * MARGIN) / 2;
	if (w < 160)
		w = 160;
	planet_resize(s, EARTH, &W.p[0], w);
	planet_resize(s, MARS, &W.p[1], w);
	watch_resize(s, &W.p[2], w);
	map_resize(s, &W.p[MAP], 2 * w + GAP);
	W.order[MAP] = MAP;

	if (!wide(s) && W.layout != L_LEFT)
		W.layout = L_RIGHT;
	W.map_on = wide(s) && W.p[MAP].h + 2 * MARGIN <= s->h &&
		   W.p[MAP].w + W.p[0].w + GAP + 2 * MARGIN <= s->w;
	if (!W.map_on && W.focus == MAP) {
		W.p[MAP].focused = 0;
		W.focus = 0;
		W.p[0].focused = 1;
	}
	place(s, W.layout);
	for (int i = 0; i < NP; i++) {
		W.p[i].x = W.p[i].dx;
		W.p[i].y = W.p[i].dy;
	}
	W.gliding = 0;
	W.reset = 1;
}

static void next_layout(struct ss *s, double t)
{
	int n = wide(s) ? NLAYOUTS : 2, l;

	do
		l = rnd() % n;
	while (l == W.layout && l != L_SCATTER);
	W.layout = l;

	for (int i = NC - 1; i > 0; i--) {
		int j = rnd() % (i + 1), tmp = W.order[i];

		W.order[i] = W.order[j];
		W.order[j] = tmp;
	}
	for (int i = 0; i < NP; i++) {
		W.p[i].sx = W.p[i].x;
		W.p[i].sy = W.p[i].y;
	}
	place(s, W.layout);
	W.glide_start = t;
	W.gliding = 1;
	term_shuffle(t);
}

static void add_rect(Region r, int x, int y, int w, int h)
{
	XRectangle rect = { x, y, w, h };

	XUnionRectWithRegion(&rect, r, r);
}

/*
 * Draw one frame: move the windows if a glide is under way, refresh the
 * terminal where it shows (dirty holds what changed there; everything if
 * exposed), then put the windows on top.
 */
void wm_draw(struct ss *s, double t, Region dirty, int exposed)
{
	Region cover = XCreateRegion();
	int moved[NP] = { 0 }, refocus = 0, n = W.map_on ? NP : NC, i;
	XRectangle box;

	if (W.reset) {
		W.next_layout = t + LAYOUT_SECS;
		W.next_focus = t + FOCUS_SECS;
		W.reset = 0;
	}
	if (t >= W.next_layout) {
		next_layout(s, t);
		W.next_layout = t + LAYOUT_SECS;
	}
	if (t >= W.next_focus) {
		W.p[W.focus].focused = 0;
		W.focus = (W.focus + 1) % n;
		W.p[W.focus].focused = 1;
		W.next_focus = t + FOCUS_SECS;
		refocus = 1;
	}

	if (W.gliding) {
		int done = 1;

		for (i = 0; i < n; i++) {
			struct panel *p = &W.p[W.order[i]];
			double k = (t - W.glide_start - i * STAGGER) / GLIDE;
			int x, y;

			k = k < 0 ? 0 : k > 1 ? 1 : k;
			done &= k >= 1;
			k = k * k * (3 - 2 * k);
			x = p->sx + (p->dx - p->sx) * k + 0.5;
			y = p->sy + (p->dy - p->sy) * k + 0.5;
			if (x != p->x || y != p->y) {
				add_rect(dirty, p->x, p->y, p->w, p->h);
				p->x = x;
				p->y = y;
				moved[W.order[i]] = 1;
			}
		}
		W.gliding = !done;
	}

	planet_draw(s, EARTH, &W.p[0], t);
	planet_draw(s, MARS, &W.p[1], t);

	if (exposed)
		add_rect(dirty, 0, 0, s->w, s->h);
	for (i = 0; i < n; i++)
		add_rect(cover, W.p[i].x, W.p[i].y, W.p[i].w, W.p[i].h);
	XSubtractRegion(dirty, cover, dirty);
	if (!XEmptyRegion(dirty)) {
		XClipBox(dirty, &box);
		XSetRegion(s->dpy, s->gc, dirty);
		XCopyArea(s->dpy, term_pixmap(), s->win, s->gc, box.x, box.y,
			  box.width, box.height, box.x, box.y);
		XSetClipMask(s->dpy, s->gc, None);
	}

	/* The planets change every frame, the map every other, the watch once a second. */
	for (i = 0; i < n; i++) {
		struct panel *p = &W.p[i];
		int changed = i < 2 || (i == 2 ? watch_draw(s, p, refocus) : map_draw(s, p, t, refocus));

		if (changed || moved[i] || exposed)
			XCopyArea(s->dpy, p->pm, s->win, s->gc, 0, 0, p->w, p->h, p->x, p->y);
	}
	XDestroyRegion(cover);
}

void wm_free(struct ss *s)
{
	planet_free(s, EARTH);
	planet_free(s, MARS);
	watch_free(s, &W.p[2]);
	map_free(s, &W.p[MAP]);
	for (int i = 0; i < NP; i++) {
		if (W.p[i].pm)
			XFreePixmap(s->dpy, W.p[i].pm);
		W.p[i].pm = 0;
	}
}
