<p align="center"><img src="docs/screen.png" alt="zek-ss running full screen at 3440x1440"></p>

```
███████╗ ███████╗ ██╗  ██╗        ███████╗ ███████╗
╚══███╔╝ ██╔════╝ ██║ ██╔╝        ██╔════╝ ██╔════╝
  ███╔╝  █████╗   █████╔╝  █████╗ ███████╗ ███████╗
 ███╔╝   ██╔══╝   ██╔═██╗  ╚════╝ ╚════██║ ╚════██║
███████╗ ███████╗ ██║  ██╗        ███████║ ███████║
╚══════╝ ╚══════╝ ╚═╝  ╚═╝        ╚══════╝ ╚══════╝
   mission control for your idle screen  ·  C + Xlib  ·  30 fps  ·  ~2% of a core
```

**zek-ss** is an X11 screensaver that turns your monitor into a busy
spacecraft operations console. Shells scroll, a btop-style monitor graphs your
real machine, Earth and Mars turn under their satellites, a rugged watch keeps
time, and a ground track map follows the craft across a world in real day and
night. Every minute the whole screen rearranges itself.

It's written in plain C against Xlib. There's no toolkit, no OpenGL, no image
files and no threads, and it stays cheap enough to leave running all night.

```
zek@orbit
---------
Lang ........ C99, ~4.3k lines in 11 files
Deps ........ libX11, libm. That's the list.
Render ...... Xlib pixmaps + dirty regions, zero GPU work of its own
Frame rate .. 30 fps, absolute-deadline sleep, no busy loop
CPU ......... ~2.5% of one core at 3440x1440
Memory ...... ~5-6 MB resident
Binary ...... ~400 KB
Threads ..... 1
Plugs into .. xscreensaver, or any window, or the root window
License ..... GPL-3.0-or-later
```

---

## `$ ls /dev/screen`

<table>
<tr>
<td width="50%"><img src="docs/monitor.png" alt="btop-style monitor pane"></td>
<td width="50%">

### `btop` pane, all real

Per-core CPU meters and history, memory, swap, disk and network graphs, and
the busiest processes, read straight from `/proc` once a second. It sits in
a tmux-style split between two shells that never stop typing: `make -j8`,
`dmesg -w`, `rsync`, `xxd`, and telemetry from the satellites in the windows
above.

</td>
</tr>
<tr>
<td width="50%">

### `orbit: earth` / `orbit: mars`

Textured, sunlit spheres drawn pixel by pixel. Earth comes from coastline
polygons and Mars from noise plus the classic albedo features: Syrtis Major,
Hellas, Valles Marineris. Five craft orbit each, Phobos and Deimos included.
Under each globe are live figures: Julian date, sidereal time, Moon phase,
Mars sol date and time, the season at Jezero, and the light time to Mars.

</td>
<td width="50%"><img src="docs/planets.png" alt="Earth and Mars windows"></td>
</tr>
<tr>
<td width="50%"><img src="docs/watch.png" alt="analog-digital watch"></td>
<td width="50%">

### `clock: local`

A rugged analog-digital watch built entirely from Xlib arcs and polygons:
a faceted octagonal case, guarded pushers, a compass bezel, screws, lume, a
recessed LCD with ghost segments, sub-dials for compass and UTC, and a
needle driven by your **real CPU temperature**.

</td>
</tr>
<tr>
<td width="50%">

### `track: earth`

A ground track map. The day and night line comes from the Sun's actual
position right now, with twilight and the lights of towns after dark. The
satellites trace their paths over it, past in bright and future in dim,
along with the deep space antennas at Goldstone, Madrid and Canberra.

</td>
<td width="50%"><img src="docs/map.png" alt="ground track map"></td>
</tr>
</table>

---

## `$ watch -n 60 rearrange`

<p align="center"><img src="docs/glide.gif" alt="the windows and panes gliding to a new arrangement"></p>

Every 60 seconds:

- **Windows:** the floating windows glide to a new i3-style layout (column,
  row, split or scatter), peeling away one after another on smooth
  ease-in/ease-out curves.
- **Panes:** the panes swap places and change width at the same moment, still
  typing and graphing while they slide.
- **Status bar:** it slides from the bottom edge to the top, or back.
- **Monitor:** windows always land beside the monitor pane, never on top of
  it.
- **Focus:** separately, it hops to the next window every 23 seconds.

Nothing sits on the same pixels for long, so your panel doesn't burn in.

---

## `$ make && ./zek-ss`

You need an X11 session, a C compiler and the Xlib headers. On Debian or
Ubuntu:

```sh
sudo apt install gcc libx11-dev
```

Build and run:

```sh
make
./zek-ss            # in a window of its own (resizable, great for testing)
./zek-ss --root     # straight onto the desktop's root window
```

Install it system-wide (to `/usr/local/bin`; set `PREFIX` to change that):

```sh
sudo make install
sudo make uninstall   # to remove it again
```

The finished binary needs only `libx11-6`, which every X11 desktop already
has.

### As an xscreensaver hack

zek-ss follows the xscreensaver rules:

- it draws into the window passed in `XSCREENSAVER_WINDOW`;
- it never reads the keyboard or mouse;
- it exits cleanly on `SIGTERM`;
- it adapts when the window is resized.

To use it, install it as above and add it to the `programs:` list in
`~/.xscreensaver`:

```
programs:                                                   \
  ...                                                       \n\
  "zek-ss"            zek-ss                                \n\
```

Then pick it in `xscreensaver-settings`.

---

## `$ cat /proc/$(pidof zek-ss)/status`

The look comes from a handful of habits that keep it light:

| Trick | Effect |
|-------|--------|
| Background lives in one off-screen pixmap | only changed rows are redrawn and copied |
| Each window has its own pixmap | redrawn only when its content changes |
| Planet pixels precomputed per resize | turning a globe is one table lookup per pixel |
| Watch face cached | only the hands and LCD redraw, once a second |
| Map at 15 fps, shading every 10 s | craft move a pixel or two, the terminator 0.25° a minute |
| Every colour and gradient built at startup | no colour math per frame |
| Sleep to an absolute deadline | steady 30 fps; it never spins |

Adapts to any screen: three panes from 2400 px wide, two from 1400 px, one
below that. Windows, fonts and the map all scale to fit.

---

## `$ grep -c real`

Honest labelling. What's real:

- **The monitor:** CPU, memory, disk, network and processes.
- **The watch:** time, date and CPU temperature.
- **The host lines:** uptime, load, memory and kernel.
- **The sky:** the Sun, the Moon, sidereal time, the map's day and night, and
  the Mars clock, season and light time. These are computed from the clock
  with published formulas.

What's for show:

- the shell sessions;
- the ZK satellites;
- space weather;
- the Martian weather;
- planets turning about 718 times faster than reality, so you can watch them
  move.

---

## `$ tree`

```
.
├── main.c     display, window, colours, fonts, the frame loop
├── term.c     shell sessions, tmux panes, status bar, pane glides
├── mon.c      the btop-style monitor, fed by /proc
├── wm.c       i3-style floating windows: layouts, glides, focus
├── planet.c   Earth and Mars: lit spheres, orbits, satellites, moons
├── watch.c    the analog-digital watch
├── map.c      ground tracks over real day and night
├── astro.c    Julian date, sidereal time, Sun, Moon, Mars clock
├── host.c     uptime, load, memory, CPU temperature, kernel
├── land.c     coastlines and their rasterizer
├── mars.c     procedural Mars albedo map
├── ss.h       shared structs and prototypes
└── COPYING    the GNU General Public License, version 3
```

---

## `$ man zek-ss`

Want the internals? [DESCRIPTION.md](DESCRIPTION.md) covers:

- how each window is drawn;
- the math behind the sky;
- how glides and placement work;
- the burn-in strategy;
- the performance numbers and how they were measured;
- how all of this was tested.

---

## `$ cat COPYING`

Copyright (C) 2026 Ezekiel Edmund O. Baniaga

zek-ss is free software: you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version. It is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY. See [COPYING](COPYING) for the full text.

In short: use it, study it, change it and share it freely. If you distribute
it or a modified version, you must do so under the same license, with the
source code.

<p align="center"><sub>zek@orbit:~$ <b>█</b></sub></p>
