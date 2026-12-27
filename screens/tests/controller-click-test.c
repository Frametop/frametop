// Keep assert() live even if someone builds the tests with -DNDEBUG: this
// file must always actually test.
#undef NDEBUG
#include <assert.h>
#include "../controller-click.h"
static struct ft_event event(enum ft_event_type t, bool down, double x, double y) {
    return (struct ft_event){.type=t,.screen=0,.button=BTN_LEFT,.pressed=down,.controller=true,.x=x,.y=y};
}
int main(void) {
    struct ft_controller_click c={.threshold=8};
    struct ft_event e=event(FT_BUTTON,true,100,100);
    assert(ft_controller_click_filter(&c,&e,2));
    e=event(FT_MOTION,false,112,108);
    assert(!ft_controller_click_filter(&c,&e,2));
    assert(c.held && !c.dragging && c.suppressed==1);
    e=event(FT_BUTTON,false,116,111);
    assert(ft_controller_click_filter(&c,&e,2));
    assert(e.x==100 && e.y==100 && c.clicks==1 && !c.held);
    e=event(FT_BUTTON,true,100,100);ft_controller_click_filter(&c,&e,1);
    e=event(FT_MOTION,false,109,100);assert(ft_controller_click_filter(&c,&e,1));
    assert(c.dragging && c.drags==1);
    e=event(FT_MOTION,false,101,100);assert(ft_controller_click_filter(&c,&e,1));
    e=event(FT_BUTTON,false,103,100);assert(ft_controller_click_filter(&c,&e,1));
    assert(e.x==103 && c.clicks==1 && !c.held && !c.dragging);
    e=event(FT_BUTTON,true,100,100);ft_controller_click_filter(&c,&e,1);
    e=event(FT_LEAVE,false,0,0);assert(!ft_controller_click_filter(&c,&e,1));
    e=event(FT_BUTTON,false,800,900);e.screen=1;ft_controller_click_filter(&c,&e,1);
    assert(e.screen==0 && e.x==100 && c.clicks==2);
    e=event(FT_BUTTON,true,100,100);ft_controller_click_filter(&c,&e,1);
    e=event(FT_MOTION,false,101,100);e.screen=1;
    assert(ft_controller_click_filter(&c,&e,1) && c.dragging);
    e=event(FT_BUTTON,false,101,100);ft_controller_click_filter(&c,&e,1);
    c.threshold=0;
    e=event(FT_BUTTON,true,100,100);ft_controller_click_filter(&c,&e,1);
    e=event(FT_MOTION,false,101,100);assert(ft_controller_click_filter(&c,&e,1) && !c.held);
    c.threshold=8;
    e=event(FT_BUTTON,true,100,100);ft_controller_click_filter(&c,&e,1);
    e=event(FT_BUTTON,true,100,100);e.button=BTN_RIGHT;ft_controller_click_filter(&c,&e,1);
    assert(!c.held);
    // The 3D mouse's laser: a short drag stays a drag, and the release stays where it was.
    e=event(FT_BUTTON,true,100,100);e.controller=false;assert(ft_controller_click_filter(&c,&e,1) && !c.held);
    e=event(FT_MOTION,false,104,100);assert(ft_controller_click_filter(&c,&e,1));
    e=event(FT_BUTTON,false,106,100);e.controller=false;
    assert(ft_controller_click_filter(&c,&e,1) && e.x==106 && c.clicks==2 && c.suppressed==1);
    // A remote display (index 101) is held still as the desktop is, and a floating window (3) too.
    for (int i=0;i<2;++i) {
        const int panel=i?101:3;
        c=(struct ft_controller_click){.threshold=32};
        e=event(FT_BUTTON,true,831,751);e.screen=panel;assert(ft_controller_click_event(&c,&e,1,100));
        e=event(FT_MOTION,false,845,760);e.screen=panel;assert(!ft_controller_click_event(&c,&e,1,100));
        // The press's own edge is kept; the other side's leave goes through and ends nothing.
        e=event(FT_LEAVE,false,0,0);e.screen=panel;assert(!ft_controller_click_event(&c,&e,1,100));
        e=event(FT_LEAVE,false,0,0);e.screen=i?0:101;assert(ft_controller_click_event(&c,&e,1,100) && c.held);
        // Let go over the other side: the release goes back to the panel pressed, so nothing stays held there.
        e=event(FT_BUTTON,false,5,5);e.screen=i?0:101;assert(ft_controller_click_event(&c,&e,1,100));
        assert(e.screen==panel && e.x==831 && e.y==751 && c.clicks==1 && !c.held);
        // Moved past the radius it drags, and lets go where it is.
        e=event(FT_BUTTON,true,100,100);e.screen=panel;ft_controller_click_event(&c,&e,1,100);
        e=event(FT_MOTION,false,140,100);e.screen=panel;assert(ft_controller_click_event(&c,&e,1,100) && c.dragging);
        e=event(FT_BUTTON,false,150,100);e.screen=panel;assert(ft_controller_click_event(&c,&e,1,100));
        assert(e.x==150 && c.drags==1 && c.clicks==1);
        // The 3D mouse and a real mouse on it are left alone.
        e=event(FT_BUTTON,true,100,100);e.screen=panel;e.controller=false;
        assert(ft_controller_click_event(&c,&e,1,100) && !c.held);
        e=event(FT_MOTION,false,103,100);e.screen=panel;assert(ft_controller_click_event(&c,&e,1,100));
        e=event(FT_BUTTON,false,103,100);e.screen=panel;e.controller=false;ft_controller_click_event(&c,&e,1,100);
    }
    // A panel whose scale isn't known yet counts as 1.
    c=(struct ft_controller_click){.threshold=32};
    e=event(FT_BUTTON,true,100,100);ft_controller_click_event(&c,&e,0,100);
    e=event(FT_MOTION,false,110,100);assert(!ft_controller_click_event(&c,&e,0,100));
}
