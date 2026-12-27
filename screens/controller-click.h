#ifndef FT_CONTROLLER_CLICK_H
#define FT_CONTROLLER_CLICK_H
#include <math.h>
#include <linux/input-event-codes.h>
#include "vr.h"
struct ft_controller_click {
    bool held, dragging;
    int screen;
    int at;             // the panel of the press's own side (desktop or remote) the pointer was on last
    uint32_t buttons;
    double x, y, threshold, radius;
    double at_x, at_y;  // where on it
    unsigned long suppressed, clicks, drags;
};
// The buttons that are down. Every one counts, also a release for a panel that has gone (a window
// its own press closed).
static inline void ft_controller_click_buttons(struct ft_controller_click *c, const struct ft_event *e) {
    if (e->type != FT_BUTTON || e->button < BTN_LEFT || e->button >= BTN_LEFT+8) return;
    const uint32_t bit = 1u << (e->button-BTN_LEFT);
    if (e->pressed) c->buttons |= bit; else c->buttons &= ~bit;
}
// Hold the desktop position at press time until movement exceeds a logical-pixel
// radius. No timer or delayed button-down. Only a hand controller's press starts
// it: the 3D mouse drives a laser too, and its short drags must stay drags.
static inline bool ft_controller_click_filter(struct ft_controller_click *c,
                                              struct ft_event *e, double scale) {
    ft_controller_click_buttons(c, e);
    if (e->type == FT_BUTTON && e->pressed) {
        if (e->button == BTN_LEFT && e->controller && !c->held && c->threshold > 0) {
            c->held = true; c->dragging = false; c->screen = e->screen;
            c->x = e->x; c->y = e->y; c->radius = c->threshold * scale;
        } else if (e->button != BTN_LEFT) {
            c->held = false; // Multi-button gestures retain their usual semantics.
        }
    } else if (e->type == FT_MOTION && c->held && !c->dragging) {
        if (e->screen == c->screen && hypot(e->x-c->x, e->y-c->y) <= c->radius) {
            ++c->suppressed;
            return false;
        }
        c->dragging = true; ++c->drags;
    } else if (e->type == FT_BUTTON && e->button == BTN_LEFT && !e->pressed && c->held) {
        if (!c->dragging) {
            e->screen = c->screen; e->x = c->x; e->y = c->y;
            ++c->clicks;
        }
        c->held = false; c->dragging = false;
    } else if (e->type == FT_LEAVE && c->held) {
        return false; // Preserve the implicit grab through tiny edge excursions.
    }
    return true;
}
// The same for every panel: the desktop's screens, floating windows and remote displays, whose
// indexes start at `remote`. The desktop and the remote displays are two sides, each with its own
// pointer and held buttons:
// - a leave from the side that isn't pressed isn't the press's own edge, so it goes through;
// - a drag let go over that side comes up on the press's side, where it was last: a release on the
//   other side would leave the button held on the one it went down on;
// - another device's press over that side ends the hold: each release then stays where it came up.
static inline bool ft_controller_click_event(struct ft_controller_click *c, struct ft_event *e,
                                             double scale, int remote) {
    const bool across = c->held && (e->screen >= remote) != (c->screen >= remote);
    if (across && e->type == FT_LEAVE) return true;
    if (across && e->type == FT_BUTTON && e->button == BTN_LEFT) {
        if (e->pressed) c->held = c->dragging = false;
        else if (c->dragging) e->screen = c->at, e->x = c->at_x, e->y = c->at_y;
    }
    const bool held = c->held;
    if (!ft_controller_click_filter(c, e, scale > 0 ? scale : 1)) return false;
    if (c->held && (!held || (e->type == FT_MOTION && !across)))
        c->at = e->screen, c->at_x = e->x, c->at_y = e->y;
    return true;
}
#endif
