# zek-ss

A very lightweight screensaver for X11, written in C. It aims to look good while
using as little CPU, GPU and memory as possible.

The background is a busy terminal split into tmux panes: two shell sessions
and a system monitor in the style of btop, with real per-core CPU, memory,
disk, network and the busiest processes, all read from `/proc`. On narrower
screens it drops panes to fit. Floating windows sit on top, styled like i3:

- Earth and Mars turning under their satellites and moons, with live sky
  data: Julian date, sidereal time, the Sun and Moon, Mars sol date, Mars
  time and season, and the Earth-Mars light time. These are computed from the
  clock; the space weather and Mars weather are made up.
- A rugged analog-digital watch with a compass, a UTC dial and a CPU
  thermometer, plus real readings from the machine: uptime, load, memory,
  CPU temperature, kernel.
- On wide screens, a map with the satellites' ground tracks, the real day
  and night, and the deep space antennas.

Every minute the windows glide to a new arrangement, and the panes behind
them swap places and change width, so nothing sits on the same pixels for
long. It works as an xscreensaver hack, and can also run on its own in a
window.

## Requirements

- An X11 session
- gcc
- Xlib headers (`libx11-dev`), needed only to build

On Debian or Ubuntu:

    sudo apt install gcc libx11-dev

The built program only needs the Xlib runtime library (`libx11-6`), which any
X11 desktop already has.

## Build

    make

## Run

    ./zek-ss           # in a window of its own, for testing
    ./zek-ss --root    # on the root window

Under xscreensaver it draws into the window given in `XSCREENSAVER_WINDOW`.
