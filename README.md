# zek-ss

A very lightweight screensaver for X11, written in C. It aims to look good while
using as little CPU, GPU and memory as possible.

It works as an xscreensaver hack, and can also run on its own in a window.

## Requirements

- An X11 session
- gcc
- Xlib headers (`libx11-dev`), needed only to build

On Debian or Ubuntu:

    sudo apt install gcc libx11-dev

The built program only needs the Xlib runtime library (`libx11-6`), which any
X11 desktop already has.
