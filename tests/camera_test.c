#include "camera.h"

#include <assert.h>
#include <math.h>

static bool near(double a, double b, double tolerance)
{
    return fabs(a - b) <= tolerance;
}

static Camera fresh(void)
{
    Camera c;
    camera_reset(&c);
    return c;
}

static void run(Camera *c, int fps, double seconds)
{
    for (int i = 0; i < fps * seconds; i++)
        camera_update(c, 1.0 / fps);
}

static void zoom_keeps_the_point_under_the_cursor(void)
{
    Camera c = fresh();
    Vec2 cursor = {700, 300};
    camera_zoom(&c, 8, cursor);
    for (int i = 0; i < 200; i++) {
        camera_update(&c, 1.0 / 75);
        assert(near(c.pos.x + cursor.x / c.scale, 700, 1e-6));
        assert(near(c.pos.y + cursor.y / c.scale, 300, 1e-6));
    }
    assert(c.scale == 8 && !camera_moving(&c));
}

static void zoom_stays_in_range(void)
{
    Camera c = fresh();
    camera_zoom(&c, 1e9, (Vec2){0});
    assert(c.target == MAX_SCALE);
    camera_zoom(&c, 1e-9, (Vec2){0});
    assert(c.target == MIN_SCALE);
}

static void drag_at(Camera *c, int px_per_step, int steps)
{
    camera_grab(c, 0);
    for (int i = 1; i <= steps; i++)
        camera_drag(c, (Vec2){px_per_step, 0}, (Vec2){0}, (uint32_t)i * 10);
}

static void frame_rate_does_not_change_motion(void)
{
    Camera a = fresh(), b = fresh();
    camera_zoom(&a, 5, (Vec2){400, 400});
    camera_zoom(&b, 5, (Vec2){400, 400});
    run(&a, 60, 0.25);
    run(&b, 144, 0.25);
    assert(near(a.scale, b.scale, 1e-9));

    a = fresh(), b = fresh();
    drag_at(&a, 10, 50);
    drag_at(&b, 10, 50);
    camera_release(&a, 500);
    camera_release(&b, 500);
    run(&a, 60, 0.5);
    run(&b, 144, 0.5);
    assert(near(a.pos.x, b.pos.x, 1e-6));
}

static void glide_follows_the_drag_and_stops(void)
{
    Camera c = fresh();
    drag_at(&c, 10, 50); // 10 px every 10 ms
    assert(near(c.pos.x, -500, 1e-9));
    camera_release(&c, 500);
    assert(near(c.velocity.x, 1000, 1));
    run(&c, 75, 3);
    assert(c.pos.x < -600 && !camera_moving(&c));
}

static void holding_still_cancels_the_glide(void)
{
    Camera c = fresh();
    drag_at(&c, 10, 50);
    camera_release(&c, 1000);
    assert(!camera_moving(&c));
}

static void same_millisecond_events_are_finite(void)
{
    Camera c = fresh();
    camera_grab(&c, 5);
    camera_drag(&c, (Vec2){1, 1}, (Vec2){0}, 5);
    assert(isfinite(c.velocity.x) && c.velocity.x > 0);
}

static void mirror_flips_the_view_in_place(void)
{
    Camera c = fresh();
    camera_mirror(&c, 1920, 1920);
    assert(c.pos.x == 0);

    c.scale = c.target = 4;
    c.pos.x = 100; // shows 100..580, which is 1340..1820 from the other side
    camera_mirror(&c, 1920, 1920);
    assert(c.pos.x == 1340);
}

int main(void)
{
    zoom_keeps_the_point_under_the_cursor();
    zoom_stays_in_range();
    frame_rate_does_not_change_motion();
    glide_follows_the_drag_and_stops();
    holding_still_cancels_the_glide();
    same_millisecond_events_are_finite();
    mirror_flips_the_view_in_place();
}
