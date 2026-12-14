# zek-ss: technical description

This is the long version. The [README](README.md) shows what zek-ss looks like;
this file explains how it works: the frame loop, every element on screen, how
things move, what is real and what is invented, how it stays cheap, and how it
was tested.

Contents

1. [Goals](#1-goals)
2. [Architecture](#2-architecture)
3. [The frame loop](#3-the-frame-loop)
4. [Drawing model](#4-drawing-model)
5. [The terminal background](#5-the-terminal-background)
6. [The system monitor pane](#6-the-system-monitor-pane)
7. [The planet windows](#7-the-planet-windows)
8. [The watch window](#8-the-watch-window)
9. [The ground track map](#9-the-ground-track-map)
10. [Sky and clock computations](#10-sky-and-clock-computations)
11. [Animation and the window manager](#11-animation-and-the-window-manager)
12. [Burn-in protection](#12-burn-in-protection)
13. [Adapting to the screen size](#13-adapting-to-the-screen-size)
14. [Running under xscreensaver](#14-running-under-xscreensaver)
15. [Performance](#15-performance)
16. [Testing](#16-testing)
17. [Real and made-up data](#17-real-and-made-up-data)
18. [Known limits](#18-known-limits)

---

## 1. Goals

- **Look good**: a dense, believable "ops console" in the colours of the
  desktop it runs on (cyan `#00e5ff`, dark teal `#1d3a42`).
- **Stay smooth**: a steady 30 frames a second, with no stutter when windows
  move.
- **Cost almost nothing**: a few percent of one core, a few megabytes of
  memory, no GPU work beyond what the X server does to copy pixels.
- **Few dependencies**: C99, Xlib and libm. No toolkit, no OpenGL, no image
  files, no threads.
- **Behave as an xscreensaver hack**: draw where told, never read input, exit
  cleanly on a signal.

## 2. Architecture

About 4,300 lines of C in eleven files, all sharing one header:

| File       | Role |
|------------|------|
| `main.c`   | Display setup, window selection, colours, fonts, signals, the frame loop |
| `term.c`   | The background: two fake shell sessions, tmux panes, status bar, pane gliding |
| `mon.c`    | The btop-style monitor pane, fed from `/proc` |
| `wm.c`     | The i3-style floating windows: frames, layouts, gliding, focus, placement |
| `planet.c` | Earth and Mars: textured, lit spheres with satellites, moons and orbits |
| `watch.c`  | The analog-digital watch |
| `map.c`    | The ground track map with real day and night |
| `astro.c`  | Julian date, sidereal time, the Sun, the Moon, the Mars clock and season, Earth-Mars distance |
| `host.c`   | Uptime, load, memory, CPU temperature and kernel of the machine it runs on |
| `land.c`   | Coastline polygons for Earth and a scanline rasterizer for them |
| `mars.c`   | A procedural Mars albedo map |
| `ss.h`     | Shared structs and prototypes |

Data flows one way: `astro.c` and `host.c` update global structs once a
second; everything else reads them while drawing.

```
            once a second                      every frame (30 fps)
  ┌────────────┐  ┌──────────┐      ┌──────────┐ dirty  ┌──────────┐
  │ astro.c    │  │ host.c   │      │ term.c   │ region │ wm.c     │
  │ sky, clock │  │ /proc,   │ ───▶ │ shells,  │ ─────▶ │ windows, │ ──▶ window
  └────────────┘  │ /sys     │      │ monitor  │        │ glides   │
                  └──────────┘      └──────────┘        └──────────┘
                                         ▲                   │
                                         └── term_shuffle ◀──┘ (every minute)
```

## 3. The frame loop

`main()` runs one loop at `FPS` (30):

1. Drain X events: `ConfigureNotify` (resize), `Expose` and, in its own
   window, `WM_DELETE_WINDOW`.
2. On resize: rebuild the terminal first, then the windows, since the window
   layout depends on where the terminal's monitor pane is.
3. Once a second: `astro_update()` and `host_update()`.
4. `term_step()` advances the shells and adds whatever it redrew to a region.
5. `wm_draw()` moves windows, copies the changed part of the terminal to the
   screen, then copies each window that changed on top.
6. `XSync()` once, then sleep with `clock_nanosleep(TIMER_ABSTIME)` to an
   absolute deadline 1/30 s after the last one. If a frame runs late, the
   deadline resets to now instead of trying to catch up, so a slow moment
   never turns into a burst of frames.

All animation is driven by `t`, seconds since start on the monotonic clock, so
movement speed doesn't depend on the frame rate.

## 4. Drawing model

Nothing is drawn straight to the screen except copies:

- The **terminal** lives in one full-screen pixmap. It is only touched where
  something changed.
- Each **floating window** has its own pixmap, redrawn only when its content
  changes.
- Every frame, the terminal's changed area, minus the rectangles the windows
  cover, is copied to the screen through a clip region (`XSetRegion`), then
  each window that changed or moved is copied on top.

This keeps traffic to the X server small: a typical frame copies a few text
rows and two planet windows. Colours are computed once from the visual's
channel masks (`ss_color`, `ss_mix`) and stored as ready pixel values; all
gradients and shading ramps are built at startup, never per frame.

The planets and the map write pixels into an `XImage` in client memory and
send it with one `XPutImage`. When the image is 32 bits per pixel in native
byte order, which it is on any normal TrueColor display, rows are written
directly as `uint32_t` instead of through `XPutPixel`.

## 5. The terminal background

### Sessions

Two independent fake shells (`zek@orbit` and `zek@dsn-gw`) each keep a ring
of 256 lines. A line is drawn in two colours (a prefix such as a prompt or a
log tag, then the rest). Each session is a small state machine:

```
PROMPTING ──▶ TYPING (one character every 1-4 frames, longer pauses at spaces)
    ▲              │
    └── RUNNING ◀──┘ (prints output in bursts at the command's own pace)
```

Commands are picked at random, weighted, from fourteen programs, each with its
own output length and rhythm:

| Command | Output |
|---------|--------|
| `make -j8` | fast compile lines with occasional warnings |
| `dmesg -w` | kernel messages at irregular intervals |
| `orbitctl track --body earth/mars --follow` | live telemetry of the craft in the planet windows, from the same orbit model |
| `ping`, `xxd`, `git log`, `rsync` | the classics, with plausible numbers |
| `uptime` | invented, with the real clock time |
| `sensors` | the real CPU temperature, other values invented |
| `marsclock --site jezero` | the real Mars clock (see section 10) |
| `spacewx --now` | invented space weather |
| `dsn status --target mars` | uses the real Earth-Mars light time |
| `chronyc tracking` | plausible clock statistics |

Both sessions are filled with history at startup, so the screen is busy from
the first frame.

### Incremental drawing

Each session remembers the first line that changed and how many lines were
added since its pane was last brought up to date. A step then:

1. scrolls the pane up inside the pixmap with one `XCopyArea` if lines were
   added;
2. redraws only the changed and new rows;
3. reports that rectangle as dirty.

The cursor blinks by marking its line dirty. Long lines are cut at the pane
border, as tmux does.

### Panes and status bar

The screen is split into tmux-style panes with one-pixel borders. The border
next to the active pane (the shell that is typing) is cyan, the others teal.
A status bar shows the window list (`[orbit] 0:ops* 1:dsn- 2:btop`) and the
time, redrawn once a second. It sits at the bottom or the top, changing edge
every minute (see section 11).

A hidden session keeps running, so it is ready if the screen grows.

## 6. The system monitor pane

`mon.c` draws a btop-like monitor once a second. Every number is real:

| Box  | Source | Shows |
|------|--------|-------|
| cpu  | `/proc/stat` (deltas per core), `/proc/loadavg`, hwmon | history graph of total load, a meter and % per core, load averages, CPU temperature |
| mem  | `/proc/meminfo` | used, cache, available, swap meters |
| disk | `/proc/diskstats` (whole disks only, no partitions) | read and write rates, graph above and below an axis, peak |
| net  | `/proc/net/dev` (all interfaces but `lo`) | rx and tx rates, graph, peak |
| proc | `/proc/<pid>/stat` | busiest processes: PID, name, threads, memory, CPU %, meter |

Details:

- **History**: 600 samples per graph (ten minutes), drawn as 3-pixel bars,
  newest on the right. Colours run teal → cyan → amber with the value.
- **Process CPU %** needs two readings of each process's CPU time. Two hash
  tables (open addressing, 8,192 slots) hold the previous and current scan
  and swap roles, so nothing is allocated while running. The process scan
  runs every 2 seconds, the rest every second.
- **Layout** follows the pane: the cpu box takes up to a third of the height,
  mem, disk and net share a row, and the process list fills the rest. When
  the pane changes width, the boxes reflow.

## 7. The planet windows

Earth and Mars are textured spheres drawn pixel by pixel, without 3D
libraries.

### Precomputation (on resize)

For every pixel inside the disc, `build_disc()` works out once:

- which latitude and longitude of the surface map it shows, for the planet's
  tilt (Earth -23.4°, Mars -25.2°) and a pitch toward the viewer;
- how much light it gets from a fixed sun at the upper left: a Lambert term,
  quantized to 32 shades.

Outside the disc it writes a thin atmosphere rim in the planet's colour.

### Per frame

Turning the planet only changes longitude. `render()` adds an offset to each
precomputed longitude (fixed point, 1/64 pixel) and looks up a pixel value in
a palette indexed by surface kind and shade. That is one table lookup per
pixel, with no trigonometry. The finished disc goes to the window with one
`XPutImage`.

### Surfaces

- **Earth**: a 512×256 equirectangular land mask rasterized at startup from
  36 hand-made coastline polygons, plus a 30° grid over the sea.
- **Mars**: a procedural 512×256 albedo map: fractal value noise plus
  fourteen named regions people know from telescope views (Syrtis Major,
  Acidalia, Valles Marineris, Olympus Mons, Hellas, Argyre, …), polar ice,
  and a grid tinted toward the theme teal.

The land rasterizer fills even-odd by toggling a flag where each edge crosses
a row and running an XOR along the row. Rows are twice as wide so polygons
can run past 180° and be folded back. Each edge covers the sample rows from
`ceil(y0 - 0.5)` up to but not including its other end, so a vertex lying
exactly on a sample row is counted once. That fixed a bug that drew stray
horizontal lines.

### Orbits

Each planet has five craft. Earth has the fictional ZK-1 to ZK-5, at
inclinations borrowed from familiar orbits: 51.6° (like the ISS), 97.8°
(sun-synchronous), 28.5°, 63.4° (Molniya) and 4° (nearly equatorial). Mars
has MRO, TGO, MAVEN, and the moons Phobos and Deimos, drawn as rocks and
labelled by name. Orbits are fixed in space while the ground turns beneath
them. Points behind the planet are dimmed or hidden, and each craft drags a
14-segment fading trail. The title bar counts how many craft are in view
(`LOCK 4/5`).

Under the globe, five lines of live data: Julian date, GMST, the subsolar
point, Moon phase and space weather for Earth; Mars sol date, coordinated Mars
time, Ls and season, Jezero local time, weather and light time for Mars.

The planets turn fast on purpose: Earth once every 120 seconds (about 718
times real speed), Mars every 123 seconds.

## 8. The watch window

A rugged analog-digital watch, drawn with Xlib arcs and polygons only. All
lighting comes from the top left (315°); a surface's shade is chosen from a
16-step ramp by the angle it faces, so facets, bevels and rings look raised
or sunken.

Static parts are drawn once per resize into a cached face pixmap:

- ribbed, tapered strap;
- octagonal case with chamfered facets, four guarded pushers with ridged grips
  and lugs;
- compass bezel: 5° ticks, numbers every 30°, N in amber;
- minute track;
- four hex screws;
- textured dial with raised, framed, lume-filled markers;
- a CPU thermometer arc (20-100 °C);
- two recessed sub-dials (COMP and UTC);
- a recessed LCD showing every segment faintly as "ghost" segments, like a
  real LCD;
- the dial print "ZEK-SS" / "x86_64".

Once a second, over a copy of that face:

- the thermometer needle, from the real CPU temperature;
- the compass sub-dial, whose heading sways slowly around north-east as if
  the wrist moved, and a 24-hour UTC hand;
- the LCD: weekday, date and heading on top; HH:MM in large seven-segment
  digits (mitred, slanted hexagons) and the seconds in small ones;
- faceted hour and minute hands with lume strips, each over its own drop
  shadow, and an amber seconds hand with a counterweight.

Below the watch are four lines of real host data: uptime and load, memory and
processes, CPU temperature and kernel, Unix time and UTC offset. The title
shows the local time zone.

## 9. The ground track map

On wide screens a double-width window shows the Earth craft over a flat
(equirectangular) map.

- **Base layer**, rebuilt every 10 seconds (the terminator moves only 0.25°
  a minute): for each pixel, the Sun's elevation is computed from the real
  subsolar point. A smoothstep over about 6° gives a soft twilight band. Land,
  sea, coastlines (where the mask changes) and a 30° grid each have their own
  16-step light ramp. Sparse town lights appear on land after dark. They come
  from a hash of the pixel position, so the same towns light up every night.
- **Per redraw** (15 times a second, plenty for craft that move a pixel or
  two): copy the base, mark the subsolar point, draw the three Deep Space
  Network sites (Goldstone, Madrid, Canberra), then the tracks: 30 seconds
  behind each craft drawn bright, 12 seconds ahead dim, in 0.4-second steps.
  Lines are split where they cross the date line.
- **Readouts** under the map flow onto as many lines as the width allows:
  each craft's latitude and longitude, the subsolar point, GMST, and the
  longitudes of dawn and dusk on the equator.

The tracks come from the same orbit model and clock as the Earth window, so
they match it exactly, x718 speed included (shown in the title as `ZK x718`).

## 10. Sky and clock computations

`astro.c`, once a second from the system clock:

| Value | Method |
|-------|--------|
| Julian date | Unix time / 86400 + 2440587.5 |
| GMST | linear formula in days since J2000 |
| Sun's declination and subsolar longitude | low-precision solar position (mean longitude, mean anomaly, equation of centre, obliquity), good to about 0.01° |
| Moon age and illumination | mean synodic month from a reference new moon |
| Mars sol date, coordinated Mars time, Ls | Allison and McEwen (2000), with TT − UTC = 69.184 s |
| Jezero local mean solar time, Perseverance sol | from the 2021 landing date and Jezero's longitude (77.45° E) |
| Mars year | sols since the start of Mars Year 1 |
| Earth-Mars distance and light time | heliocentric positions of both planets from mean orbital elements (inclination ignored) |

Space weather (Kp, solar wind, density, Bz, F10.7, X-ray class) and the
Martian dust opacity are invented: each wanders in a bounded random walk that
drifts back toward the middle of its range.

## 11. Animation and the window manager

### Timeline

| Every | What happens |
|-------|--------------|
| frame (33 ms) | planets turn, craft move, shells type, terminal rows redraw |
| 67 ms | the map redraws |
| 1 s | watch, monitor, status bar, sky and host data |
| 2 s | process scan |
| 10 s | map day and night shading |
| 23 s | focus moves to the next window (its border and title turn cyan) |
| 60 s | everything rearranges |

### Window layouts

Six layouts, in the spirit of i3: a column on the right, a column on the
left, a row along the top, a row along the bottom, a split (one window on one
side, two stacked on the other) and a scatter (each window somewhere random
in its own third). The order of the three windows is shuffled too.

### Gliding

When the layout changes, each window records where it is and where it is
going, then moves along a smoothstep curve, `k²(3 − 2k)`, which starts and
stops gently. It takes 1.6 s, and each window leaves 0.2 s after the one
before, so they peel away one by one instead of moving as a block. Only the
rectangles windows leave behind are repainted from the terminal pixmap.

### Pane gliding

At the same moment, the terminal panes are shuffled. `term_shuffle()` picks a
new left-to-right order and new widths (each pane 26-42% of the screen with
three panes; the split between 42% and 58% with two). Each pane's left and
right border positions then glide to their new places over 2 s with the same
smoothstep.

- While moving, every pane is redrawn each frame at its current size: rows
  for the shells, a full reflow for the monitor. The shells keep typing and
  the monitor keeps updating during the glide.
- Where panes cross, the one travelling farthest is drawn last, so it slides
  over the others like a card.
- A pane's contents sit half a character inside its border lines. When a
  border reaches the screen edge that inset shrinks smoothly, so nothing jumps.
- When the glide ends, the panes go back to incremental drawing and the
  active pane's border is drawn cyan again.

The status bar changes edge in the same glide. It slides out of one edge of
the screen while sliding in at the other, so for a moment part of it shows at
each. Meanwhile the panes move down or up by the bar's height to make room.
Everything in the terminal is drawn relative to one offset: the height of the
part of the bar that is above the panes.

### Keeping the monitor clear

The windows never settle on top of the monitor pane:

1. The panes are shuffled first, so the monitor's final position is known.
2. The screen width outside the monitor, less a 24-pixel margin on each side,
   becomes one or two free spans.
3. The layouts are tried in random order (other than the current one), and
   each is placed within the spans if it fits. A column needs one window
   width, a row three, a split one in each span or two in one, a scatter
   three windows plus gaps.
4. The map tries the three horizontal positions (start, middle, end) of each
   span that is wide enough, at three heights. The visit order steps by 4
   through the 3×3 grid; since 4 and 9 are coprime, every position is tried
   once, starting from a random one. The map takes the spot that overlaps
   the other windows least. If no span is wide enough, the map sits that
   layout out.
5. If no layout fits at all, the screen is too small to keep the monitor
   clear, so the windows use the whole width.

Windows may briefly cross the monitor while gliding, but never stop there.

## 12. Burn-in protection

A screensaver that sits still is just a slower way to burn a panel. zek-ss
keeps every pixel changing:

- Every 60 seconds all windows move, and the terminal panes swap places and
  change width, so the monitor's box frames and the pane borders land on
  different pixels each time.
- The status bar alternates between the bottom and the top edge every
  minute, and the panes shift by its height, so the horizontal lines of the
  monitor's boxes move too.
- The shells scroll constantly and the graphs shift one bar a second.
- The planets turn and the craft move every frame; the watch hands and LCD
  change every second.
- The focus highlight moves every 23 seconds.

## 13. Adapting to the screen size

| Screen width | Panes |
|--------------|-------|
| 2400 px and up | shell, monitor, shell |
| 1400 to 2399 px | shell, monitor |
| below 1400 px | one shell |

- **Window size**: the windows are sized so all three fit stacked in one
  column, between 160 px and half the screen width wide.
- **Map**: shown only if the screen is wide enough for three windows in a row
  and the map fits beside a window column.
- **Font**: 15 px when the screen is at least 1400 px tall, otherwise 13 px;
  small labels use `6x10`.

Every size is recomputed on `ConfigureNotify`, so the program can be resized
freely in its own window.

## 14. Running under xscreensaver

- **Where it draws**: into the window ID in `XSCREENSAVER_WINDOW` (hex or
  decimal). Otherwise `--root` selects the root window, and with neither it
  opens a 1280×720 window of its own.
- **Input**: only structure and expose events are selected. The keyboard and
  mouse are never read; xscreensaver watches for activity itself.
- **Exit**: SIGTERM and SIGINT set a flag; the loop ends at the next frame and
  frees all pixmaps, images, fonts and the GC before closing the display.
- **Fonts**: core X fonts (`misc-fixed`), which every X server has; the last
  fallback is `fixed`.
- **Colours**: TrueColor pixels are computed from the visual's masks; on other
  visuals colours are allocated, falling back to black and white.

## 15. Performance

Measured on the development machine (Ryzen APU with Vega graphics, 3440×1440,
Debian 12, Xorg), over 20-second windows by reading CPU ticks from
`/proc/<pid>/stat` for the program and the X server:

| Measure | Result |
|---------|--------|
| zek-ss CPU | about 2.5% of one core |
| Extra X server CPU | about 4% of one core, steady state |
| During a 2 s glide | the X server rises to about 20% of a core for those 2 s; under 1% averaged over a minute |
| Resident memory | about 5-6 MB |
| Binary | about 400 KB, mostly the two 512×256 surface maps |
| Threads | 1 |

Where the time goes (profiled with gprof): mostly the per-pixel planet
lookup. Choices that keep the numbers down:

- nothing is redrawn unless it changed, and only changed rectangles are
  copied;
- the map redraws at 15 fps and reshades every 10 s;
- the watch face is cached;
- `/proc/<pid>` is scanned every 2 s;
- every colour and ramp is computed at startup;
- one `XSync` per frame;
- absolute-deadline sleeping.

## 16. Testing

There is no test suite in the repository; checks are done with throwaway
harnesses during development:

- **Off-screen rendering.** A small harness includes `main.c` with its `main`
  renamed, draws the full scene for N seconds into a pixmap instead of a
  window, reads it back with `XGetImage` and writes a PPM. It takes any screen
  size (3440×1440, 2560×1440, 1920×1080, 1600×900, 1280×720), so layouts can
  be checked at sizes the development machine doesn't have, without covering
  the real screen. The layout interval can be shortened at compile time
  (`-DLAYOUT_SECS=4`) to catch frames mid-glide and after settling. The
  screenshots in the README were made this way.
- **Component renders.** The watch alone, rendered at several sizes (340 and
  600 px), to check the face at both scales.
- **Land mask parity.** The rasterizer's output compared against an
  independent even-odd point-in-polygon test at widths from 512 to 1000 px.
  This found the vertex-on-scanline bug.
- **Placement stress test.** A harness that includes `wm.c` runs 400 layout
  changes at each of five screen sizes. After each change it checks that no
  window or map overlaps the monitor pane's final position and that nothing
  is off screen. The result: 0 overlaps in 2,000 layouts, the map always
  placed, and every layout still in use.
- **Pixel checks.** Scripts read the rendered PPMs to confirm, for example,
  that the active pane's borders are cyan on both sides.
- **Real runs.** The real binary run in its own window. Checked: no X errors,
  memory use, and exit code 0 after SIGINT.
- **Cost.** CPU ticks of the program and the X server compared over the same
  interval with and without constant gliding, and against an idle desktop.
- **Build.** Must compile with `-Wall -Wextra` and no warnings.

## 17. Real and made-up data

| Real | Made up |
|------|---------|
| Monitor pane: CPU, memory, disk, network, processes | Shell commands and most of their output |
| Watch: time, date, time zone, CPU temperature | Compass heading |
| Host lines: uptime, load, memory, processes, kernel | Space weather, Mars weather and dust |
| Julian date, sidereal time, Sun and Moon | The ZK satellites and their orbits |
| Day and night on the map | Town lights (positions are hashed) |
| Mars clock, season, sol, Earth-Mars light time | Planet rotation speed (x718 for Earth) |

The Mars orbiters (MRO, TGO, MAVEN) and moons are real objects, but their
orbits here are illustrative, not ephemerides.

## 18. Known limits

- **Graphs at startup**: the monitor graphs start empty and take several
  minutes to fill a wide pane.
- **Small screens**: at the 160 px minimum window width, some title bars
  crowd their right-hand text.
- **Mid-glide**: windows may pass over the monitor briefly while gliding.
- **Monochrome displays**: non-TrueColor visuals get approximate colours.
