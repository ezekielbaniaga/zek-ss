/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Ezekiel Edmund O. Baniaga */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

static volatile sig_atomic_t quit;
static unsigned int seed = 2463534242u;

static void on_signal(int sig)
{
	(void)sig;
	quit = 1;
}

unsigned int rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

double rndf(void)
{
	return rnd() / 4294967296.0;
}

/* Scale an 8-bit channel into the bits a TrueColor mask selects. */
static unsigned long channel(unsigned int c, unsigned long mask)
{
	int shift = 0, bits = 0;

	while (mask && !(mask & 1)) {
		mask >>= 1;
		shift++;
	}
	while (mask & 1) {
		mask >>= 1;
		bits++;
	}
	return (unsigned long)(bits >= 8 ? c << (bits - 8) : c >> (8 - bits)) << shift;
}

unsigned long ss_color(struct ss *s, unsigned int rgb)
{
	Visual *v = s->visual;
	XColor c;

	if (v->class == TrueColor)
		return channel(rgb >> 16 & 0xff, v->red_mask) |
		       channel(rgb >> 8 & 0xff, v->green_mask) |
		       channel(rgb & 0xff, v->blue_mask);
	c.red = (rgb >> 16 & 0xff) * 0x101;
	c.green = (rgb >> 8 & 0xff) * 0x101;
	c.blue = (rgb & 0xff) * 0x101;
	c.flags = DoRed | DoGreen | DoBlue;
	if (!XAllocColor(s->dpy, s->cmap, &c))
		return rgb & 0x808080 ? WhitePixel(s->dpy, DefaultScreen(s->dpy))
				      : BlackPixel(s->dpy, DefaultScreen(s->dpy));
	return c.pixel;
}

unsigned long ss_mix(struct ss *s, unsigned int a, unsigned int b, double t)
{
	unsigned int c = 0;

	for (int sh = 0; sh <= 16; sh += 8) {
		double x = (a >> sh & 0xff) * (1 - t) + (b >> sh & 0xff) * t;

		c |= (unsigned int)(x + 0.5) << sh;
	}
	return ss_color(s, c);
}

static double seconds(const struct timespec *ts)
{
	return ts->tv_sec + ts->tv_nsec / 1e9;
}

/* Try each name in turn; the last one is a fallback that always exists. */
static XFontStruct *load_font(Display *dpy, const char **names, int n)
{
	XFontStruct *f;

	for (int i = 0; i < n; i++)
		if ((f = XLoadQueryFont(dpy, names[i])))
			return f;
	return NULL;
}

static int load_fonts(struct ss *s)
{
	static const char *big[] = {
		"-misc-fixed-medium-r-normal--15-*-*-*-c-90-iso8859-1", "fixed",
	};
	static const char *normal[] = {
		"-misc-fixed-medium-r-normal--13-*-*-*-c-70-iso8859-1", "fixed",
	};
	static const char *small[] = { "6x10", "fixed" };
	static const char *bold[] = {
		"-misc-fixed-bold-r-normal--13-*-*-*-c-70-iso8859-1", "fixed",
	};
	int large = HeightOfScreen(DefaultScreenOfDisplay(s->dpy)) >= 1400;

	s->font = large ? load_font(s->dpy, big, 2) : load_font(s->dpy, normal, 2);
	s->small = load_font(s->dpy, small, 2);
	s->bold = load_font(s->dpy, bold, 2);
	return s->font && s->small && s->bold;
}

/*
 * xscreensaver hands us its window in XSCREENSAVER_WINDOW. Otherwise draw on
 * the root window if asked, or open a window of our own for testing.
 */
static Window pick_window(Display *dpy, int argc, char **argv, int *own)
{
	const char *env = getenv("XSCREENSAVER_WINDOW");
	Window w;

	*own = 0;
	if (env && *env) {
		char *end;
		unsigned long id = strtoul(env, &end, 0);

		if (*end == '\0' && id)
			return id;
	}
	for (int i = 1; i < argc; i++)
		if (!strcmp(argv[i], "--root") || !strcmp(argv[i], "-root"))
			return DefaultRootWindow(dpy);

	w = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 1280, 720, 0,
				BlackPixel(dpy, DefaultScreen(dpy)),
				BlackPixel(dpy, DefaultScreen(dpy)));
	XStoreName(dpy, w, "zek-ss");
	*own = 1;
	return w;
}

int main(int argc, char **argv)
{
	struct ss s = { 0 };
	XWindowAttributes wa;
	struct sigaction sa;
	struct timespec next, now;
	Atom wm_delete = None;
	double start;
	time_t last;
	int own, exposed = 1;

	s.dpy = XOpenDisplay(NULL);
	if (!s.dpy) {
		fprintf(stderr, "zek-ss: cannot open display\n");
		return 1;
	}
	s.win = pick_window(s.dpy, argc, argv, &own);
	XGetWindowAttributes(s.dpy, s.win, &wa);
	s.visual = wa.visual;
	s.cmap = wa.colormap;
	s.depth = wa.depth;
	s.w = wa.width;
	s.h = wa.height;
	XSelectInput(s.dpy, s.win, StructureNotifyMask | ExposureMask);
	if (own) {
		wm_delete = XInternAtom(s.dpy, "WM_DELETE_WINDOW", False);
		XSetWMProtocols(s.dpy, s.win, &wm_delete, 1);
		XMapWindow(s.dpy, s.win);
	}

	if (!load_fonts(&s)) {
		fprintf(stderr, "zek-ss: no usable font\n");
		XCloseDisplay(s.dpy);
		return 1;
	}
	s.gc = XCreateGC(s.dpy, s.win, 0, NULL);
	XSetGraphicsExposures(s.dpy, s.gc, False);
	XSetFont(s.dpy, s.gc, s.font->fid);

	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	seed ^= (unsigned int)time(NULL) ^ (unsigned int)getpid() << 16;
	astro_update(time(NULL));
	host_update();
	wm_init(&s);
	term_init(&s);
	term_resize(&s);
	wm_resize(&s);
	last = time(NULL);

	clock_gettime(CLOCK_MONOTONIC, &next);
	start = seconds(&next);
	while (!quit) {
		Region changed;
		double t;
		int resized = 0;

		while (XPending(s.dpy)) {
			XEvent ev;

			XNextEvent(s.dpy, &ev);
			/* i3 sends a synthetic 0x0 configure while it places a new window. */
			if (ev.type == ConfigureNotify && ev.xconfigure.width > 0 &&
			    ev.xconfigure.height > 0 &&
			    (ev.xconfigure.width != s.w || ev.xconfigure.height != s.h)) {
				s.w = ev.xconfigure.width;
				s.h = ev.xconfigure.height;
				resized = 1;
			} else if (ev.type == Expose && ev.xexpose.count == 0) {
				exposed = 1;
			} else if (ev.type == ClientMessage &&
				   (Atom)ev.xclient.data.l[0] == wm_delete) {
				quit = 1;
			}
		}
		if (resized) {
			term_resize(&s);	/* first: the windows keep clear of its monitor */
			wm_resize(&s);
			exposed = 1;
		}
		if (time(NULL) != last) {
			last = time(NULL);
			astro_update(last);
			host_update();
		}

		clock_gettime(CLOCK_MONOTONIC, &now);
		t = seconds(&now) - start;
		changed = XCreateRegion();
		term_step(&s, t, changed);
		wm_draw(&s, t, changed, exposed);
		XDestroyRegion(changed);
		exposed = 0;
		XSync(s.dpy, False);

		/* Sleep to an absolute deadline; if we fell behind, don't try to catch up. */
		next.tv_nsec += 1000000000 / FPS;
		if (next.tv_nsec >= 1000000000) {
			next.tv_nsec -= 1000000000;
			next.tv_sec++;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (seconds(&next) < seconds(&now))
			next = now;
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
	}

	wm_free(&s);
	term_free(&s);
	XFreeGC(s.dpy, s.gc);
	XFreeFont(s.dpy, s.font);
	XFreeFont(s.dpy, s.small);
	XFreeFont(s.dpy, s.bold);
	if (own)
		XDestroyWindow(s.dpy, s.win);
	XCloseDisplay(s.dpy);
	return 0;
}
