#ifndef SS_H
#define SS_H

#include <X11/Xlib.h>

#define PI 3.14159265358979323846

struct ss {
	Display *dpy;
	Window win;
	Visual *visual;
	Colormap cmap;
	int depth;
	int w, h;
	GC gc;
	XFontStruct *font;
};

/* main.c */
unsigned int rnd(void);
double rndf(void);
unsigned long ss_color(struct ss *s, unsigned int rgb);
unsigned long ss_mix(struct ss *s, unsigned int a, unsigned int b, double t);

/* land.c */
void land_rasterize(unsigned char *map, int w, int h);

/* term.c */
void term_init(struct ss *s);
void term_resize(struct ss *s);
int term_step(struct ss *s, int *y0, int *y1);
Pixmap term_pixmap(void);
void term_free(struct ss *s);

/* globe.c */
void globe_init(struct ss *s);
void globe_layout(struct ss *s);
Pixmap globe_draw(struct ss *s, double t);
XRectangle globe_rect(void);
int globe_telemetry(char *buf, int n, int i);
void globe_free(struct ss *s);

#endif
