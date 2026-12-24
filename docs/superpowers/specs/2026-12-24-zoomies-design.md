# Zoomies: design

## Why

A screen zoomer for Linux in the spirit of tsoding's boomer. Woomer, the Wayland
version, is not smooth and is hard to install. This one has to be both smooth
and easy to build.

## Goals

- Smooth zoom and drag at the monitor's refresh rate.
- Builds with system libraries only. Nothing is downloaded during the build.

## Not included

X11, GNOME (it lacks the needed protocols), config file, live update, window
picking, shader reloading, command-line options, rotated monitors.

## Approaches

- **C + Wayland + OpenGL ES (picked by the user, with Meson and Clang).** Most
  setup code, but full control of frame timing and no extra dependencies.
- **Rust + Wayland crates.** Similar code size, plus a crate tree to maintain.
- **C + raylib + grim.** Least code, but it opens a normal window and needs both
  tools installed.

## Stack

- C17, Meson, Clang. Clang is chosen with `CC=clang meson setup build`, so the
  project does not break on systems that only have GCC.
- Libraries: wayland-client, wayland-egl, EGL, GLESv2, xkbcommon.
- Build tools: wayland-scanner and wayland-protocols. The two wlr protocol files
  are copied into the project, because distros often do not package them.

## Behaviour

1. Open a fullscreen, transparent overlay with layer-shell. The compositor puts
   it on the focused monitor and reports which one that is.
2. Take a screenshot of only that monitor with wlr-screencopy and show it. The
   pointer is hidden first, or it could end up in the picture. The overlay takes
   no keyboard focus before that, so open menus stay in the picture.
   (Changed while building: capturing every monitor first hangs if one is off.)
3. Draw at the monitor's real pixel size, so scaled displays stay sharp.
4. Redraw only while something changes. Idle use is close to zero.

| Control | Action |
|---|---|
| Wheel, or hold `=` / `-` | Zoom around the cursor |
| Left drag | Move the image; it glides after release |
| `f` | Flashlight on or off |
| Ctrl + wheel | Flashlight size, while it is on |
| `m` | Mirror |
| `0` | Reset |
| `q`, Esc, right click | Quit |

## Motion

- Zoom multiplies instead of adding, so each wheel step feels the same at every
  level. Range: 0.1x to 100x.
- Zoom eases exponentially towards its target, with no sudden stop. The point
  under the cursor stays in place.
- Glide speed is measured over the last moments of the drag, not one frame.
- All motion uses elapsed time, so 60, 75 and 144 Hz feel the same.
- Pixels stay crisp when zoomed in and are smoothed when zoomed out.

## Errors

If the compositor lacks a required protocol, or capture fails, print one clear
line and exit with status 1.

## Files

- `meson.build`
- `src/main.c`: Wayland, capture, input, drawing
- `src/camera.c`, `src/camera.h`: motion maths, with no Wayland code
- `protocols/`: the two wlr protocol files
- `tests/camera_test.c`: cursor point stays fixed, same result at 60 and 144 Hz,
  zoom limits, glide stops
- `README.md`: dependencies, build, install, controls, Hyprland keybind example

## Left to the builder

Easing speeds, flashlight darkness and starting size, internal structure.
