#include "camera.h"

#include <math.h>

#define EASE_RATE 12.0   // per second, higher is snappier
#define GLIDE_FRICTION 5.0 // per second, higher stops sooner
#define GLIDE_STOP 1.0   // window pixels per second
#define DRAG_MEMORY 0.04 // seconds of dragging that decide the glide speed

// Works on the logarithm, because zoom and size are perceived as ratios.
double ease(double current, double target, double dt)
{
    double distance = log(current / target) * exp(-EASE_RATE * dt);
    return fabs(distance) < 1e-4 ? target : target * exp(distance);
}

void camera_reset(Camera *c)
{
    *c = (Camera){.scale = 1, .target = 1};
}

void camera_zoom(Camera *c, double factor, Vec2 pivot)
{
    c->target = fmin(fmax(c->target * factor, MIN_SCALE), MAX_SCALE);
    c->pivot = pivot;
}

void camera_grab(Camera *c, uint32_t time)
{
    c->dragging = true;
    c->velocity = (Vec2){0};
    c->drag_time = time;
}

// Blend a movement into the velocity, forgetting what is older than DRAG_MEMORY.
static void track_velocity(Camera *c, Vec2 delta, uint32_t time)
{
    double dt = (uint32_t)(time - c->drag_time) / 1000.0;
    double keep = exp(-dt / DRAG_MEMORY);
    // Fast mice send several events with the same millisecond timestamp.
    double gain = dt > 0 ? (1 - keep) / dt : 1 / DRAG_MEMORY;

    c->velocity.x = c->velocity.x * keep + delta.x * gain;
    c->velocity.y = c->velocity.y * keep + delta.y * gain;
    c->drag_time = time;
}

void camera_drag(Camera *c, Vec2 delta, Vec2 cursor, uint32_t time)
{
    c->pos.x -= delta.x / c->scale;
    c->pos.y -= delta.y / c->scale;
    c->pivot = cursor;
    track_velocity(c, delta, time);
}

void camera_release(Camera *c, uint32_t time)
{
    if (!c->dragging)
        return;
    c->dragging = false;
    // Holding still before letting go must not glide.
    track_velocity(c, (Vec2){0}, time);
}

void camera_mirror(Camera *c, double window_width, double image_width)
{
    c->pos.x = image_width - c->pos.x - window_width / c->scale;
    c->velocity.x = -c->velocity.x;
}

static bool gliding(const Camera *c)
{
    return !c->dragging && hypot(c->velocity.x, c->velocity.y) > GLIDE_STOP;
}

bool camera_moving(const Camera *c)
{
    return c->scale != c->target || gliding(c);
}

void camera_update(Camera *c, double dt)
{
    double old = c->scale;
    c->scale = ease(old, c->target, dt);
    c->pos.x += c->pivot.x / old - c->pivot.x / c->scale;
    c->pos.y += c->pivot.y / old - c->pivot.y / c->scale;

    if (gliding(c)) {
        double keep = exp(-GLIDE_FRICTION * dt);
        double travel = (1 - keep) / GLIDE_FRICTION;
        c->pos.x -= c->velocity.x * travel / c->scale;
        c->pos.y -= c->velocity.y * travel / c->scale;
        c->velocity.x *= keep;
        c->velocity.y *= keep;
    }
}
