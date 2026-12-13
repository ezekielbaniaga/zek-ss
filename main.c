#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include "ss.h"

#define FPS 30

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

unsigned long ss_color(struct ss *s, unsigned int rgb)
{
	XColor c;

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

static XFontStruct *load_font(Display *dpy, int big)
{
	static const char *names[] = {
		"-misc-fixed-medium-r-normal--15-*-*-*-c-90-iso8859-1",
		"-misc-fixed-medium-r-normal--13-*-*-*-c-70-iso8859-1",
		"fixed",
	};
	XFontStruct *f;

	for (int i = big ? 0 : 1; i < 3; i++)
		if ((f = XLoadQueryFont(dpy, names[i])))
			return f;
	return NULL;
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

/* Copy rows [y0, y1) of the terminal to the window, around the globe panel. */
static void blit_term(struct ss *s, int y0, int y1)
{
	Pixmap pm = term_pixmap();
	XRectangle p = globe_rect();
	int top = p.y, bot = p.y + p.height;
	int a = y0 > top ? y0 : top, b = y1 < bot ? y1 : bot;

	if (y0 < top)
		XCopyArea(s->dpy, pm, s->win, s->gc, 0, y0, s->w, (y1 < top ? y1 : top) - y0, 0, y0);
	if (y1 > bot)
		XCopyArea(s->dpy, pm, s->win, s->gc, 0, (y0 > bot ? y0 : bot), s->w,
			  y1 - (y0 > bot ? y0 : bot), 0, (y0 > bot ? y0 : bot));
	if (a < b) {
		if (p.x > 0)
			XCopyArea(s->dpy, pm, s->win, s->gc, 0, a, p.x, b - a, 0, a);
		if (p.x + p.width < s->w)
			XCopyArea(s->dpy, pm, s->win, s->gc, p.x + p.width, a,
				  s->w - p.x - p.width, b - a, p.x + p.width, a);
	}
}

int main(int argc, char **argv)
{
	struct ss s = { 0 };
	XWindowAttributes wa;
	struct sigaction sa;
	struct timespec next, now;
	Atom wm_delete = None;
	double start;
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

	s.font = load_font(s.dpy, HeightOfScreen(DefaultScreenOfDisplay(s.dpy)) >= 1400);
	if (!s.font) {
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
	globe_init(&s);
	term_init(&s);
	globe_layout(&s);
	term_resize(&s);

	clock_gettime(CLOCK_MONOTONIC, &next);
	start = seconds(&next);
	while (!quit) {
		int y0 = 0, y1 = 0, resized = 0;

		while (XPending(s.dpy)) {
			XEvent ev;

			XNextEvent(s.dpy, &ev);
			if (ev.type == ConfigureNotify &&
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
			globe_layout(&s);
			term_resize(&s);
			exposed = 1;
		}

		clock_gettime(CLOCK_MONOTONIC, &now);
		if (term_step(&s, &y0, &y1) || exposed) {
			if (exposed) {
				y0 = 0;
				y1 = s.h;
			}
			blit_term(&s, y0, y1);
			exposed = 0;
		}
		{
			XRectangle p = globe_rect();

			XCopyArea(s.dpy, globe_draw(&s, seconds(&now) - start), s.win, s.gc,
				  0, 0, p.width, p.height, p.x, p.y);
		}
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

	globe_free(&s);
	term_free(&s);
	XFreeGC(s.dpy, s.gc);
	XFreeFont(s.dpy, s.font);
	if (own)
		XDestroyWindow(s.dpy, s.win);
	XCloseDisplay(s.dpy);
	return 0;
}
