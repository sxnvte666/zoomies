#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MIN_SCALE 0.1
#define MAX_SCALE 100.0

typedef struct {
    double x, y;
} Vec2;

// "Window" is what you see, "image" is the screenshot. Both are in real pixels.
typedef struct {
    Vec2 pos;             // image point shown at the window's top left corner
    double scale, target; // scale eases towards target
    Vec2 pivot;           // window point that stays still while zooming
    Vec2 velocity;        // window pixels per second
    bool dragging;
    uint32_t drag_time;   // ms, time of the last drag event
} Camera;

// Move current towards target by the same proportion per second at any frame rate.
double ease(double current, double target, double dt);

void camera_reset(Camera *c);
void camera_zoom(Camera *c, double factor, Vec2 pivot);
void camera_grab(Camera *c, uint32_t time);
void camera_drag(Camera *c, Vec2 delta, Vec2 cursor, uint32_t time);
void camera_release(Camera *c, uint32_t time);
// Shift the view so that mirroring the image flips what is visible in place.
void camera_mirror(Camera *c, double window_width, double image_width);
bool camera_moving(const Camera *c);
void camera_update(Camera *c, double dt);
