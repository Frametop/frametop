// App panels (apppanels.c, docs/app-panels.md): the @ft_panels socket, where programs that
// run by themselves ask for panels of their own.
#pragma once

#include <wayland-server-core.h>

// Listens on the abstract socket `name` (FT_SOCK_PANELS).
void ft_apppanels_init(struct wl_event_loop *loop, const char *name);
// Every tick: a connection that hasn't named its panel in time is closed.
void ft_apppanels_tick(void);
void ft_apppanels_shutdown(void);
