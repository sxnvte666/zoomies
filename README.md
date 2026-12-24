<div align="center">

# 🐈💨 zoomies

**Your screen gets the zoomies.**
[boomer](https://github.com/tsoding/boomer), but Wayland, C and buttery smooth

[![License: WTFPL](https://img.shields.io/badge/license-WTFPL-brightgreen.svg)](LICENSE)
![C17](https://img.shields.io/badge/written%20in-C17-blue.svg)
![Wayland](https://img.shields.io/badge/Wayland-only-orange.svg)
![Vibecoded](https://img.shields.io/badge/vibecoded-yep-ff69b4.svg)

</div>

---

> [!NOTE]
> **This is my zoomer, not a product.** I wanted boomer on Wayland, so now I have boomer on Wayland. If it's useful to you too, cool, take it.

## 🔍 so what is this

You press a key, your screen freezes, and you zoom into it like a maniac. That's the whole app.

Good for:
- text made for ants
- counting pixels in your rice
- pointing at stuff while screen sharing, with a **flashlight**, like it's a crime scene
- *"zoom in. enhance."*

## 🤔 why another one

- **[boomer](https://github.com/tsoding/boomer)** is the original and it's great, but it's X11 and I'm not.
- **[woomer](https://github.com/coffeeispower/woomer)** does Wayland, but it didn't feel smooth to me, and I couldn't get it installed because of some missing dependency.

So: *screw it, I'll make my own.*

## ✨ what it does better

- 🧈 **Smooth.** Every wheel step feels the same, zoomed in or out. Zoom eases in instead of slamming the brakes, and dragging has a proper glide. Same feel on 60, 75 or 144 Hz.
- 🪶 **Tiny.** One binary, under 100 KB. No raylib, no crates, no downloads while building.
- 😴 **Lazy.** Nothing moving? Nothing gets drawn.
- 🔪 **Crisp.** Zoomed-in pixels stay pixels, not soup.

## 🎮 controls

| do this | get this |
|---|---|
| wheel, or hold `=` / `-` | zoom, right where your cursor is |
| drag with left click | move around (let go mid-move and wheee) |
| `f` | flashlight 🔦 |
| `Ctrl` + wheel | bigger or smaller flashlight |
| `m` | mirror, for some reason |
| `0` | oh god go back |
| `q`, `Esc` or right click | bye |

## 📦 building

You need Linux with Wayland, a C compiler, Meson 1.8+, and these (with headers, so the `-dev` or `-devel` packages on most distros):

- `wayland` and `wayland-protocols`
- `libxkbcommon`
- EGL and OpenGL ES 3 (Mesa, or libglvnd with the NVIDIA driver)

```sh
CC=clang meson setup build --prefix ~/.local   # gcc is fine too, I just like clang
meson compile -C build
./build/zoomies          # wheee
meson install -C build   # keep it, in ~/.local/bin, no sudo
```

If your shell can't find it after that, `~/.local/bin` isn't in your `PATH`.

Then put it on a key. Hyprland, the Lua config:

```lua
hl.bind("SUPER + Z", hl.dsp.exec_cmd("zoomies"))
```

## 🛠 config

lol no. There are a few numbers at the top of [`src/camera.c`](src/camera.c) and [`src/main.c`](src/main.c). Change them, rebuild, done:

- `EASE_RATE`: how snappy the zoom is
- `GLIDE_FRICTION`: how fast a throw stops
- `ZOOM_STEP`: how much one wheel notch does

## 💀 read this before you get excited

- **No X11.** Use the original.
- **No GNOME.** It doesn't speak the protocols this needs (wlr-layer-shell and wlr-screencopy). Hyprland works. Sway and friends should, I haven't tried.
- **No rotated monitors.** It says sorry and leaves.
- **It's a screenshot.** The video under it keeps playing, you just can't see it.

## 🤖 vibecoded

Yep. I made the decisions, [Claude Code](https://claude.com/product/claude-code) wrote the code. If that's not your cup of tea, no hard feelings.

## 📜 license

[WTFPL](LICENSE): do what the f*** you want to.

Except the two files in [`protocols/`](protocols/). Those come from [wlr-protocols](https://gitlab.freedesktop.org/wlroots/wlr-protocols), and each has its own license at the top.

## 🙏 credits

- [tsoding](https://github.com/tsoding) for [boomer](https://github.com/tsoding/boomer), the idea and the controls
- [coffeeispower](https://github.com/coffeeispower) for [woomer](https://github.com/coffeeispower/woomer), which proved it works on Wayland
- cats, for the name
