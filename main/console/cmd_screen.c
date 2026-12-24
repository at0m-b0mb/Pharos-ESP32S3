/* Pharos console - the screen: draw on it, turn it, and touch it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "console_cmds.h"
#include "pharos_bsp.h"
#include "pharos_hud.h"
#include "pharos_ui.h"

/* `screen` - force a repaint and prove the pixel path end to end. If this
 * shows something and the lenses do not, the fault is in the UI loop; if it
 * shows nothing, the fault is below LVGL. */
int cli_screen(int argc, char **argv)
{
    const bool on = !(argc >= 2 && strcmp(argv[1], "off") == 0);
    if (argc >= 2 && strcmp(argv[1], "dump") == 0) {
        /* The live widget tree, not a model of it. See the note on
         * pharos_bsp_screen_dump(). */
        return pharos_bsp_screen_dump() ? 0 : 1;
    }
    if (argc >= 2 && strcmp(argv[1], "fx") == 0) {
        /* `screen fx [mask]`: effects off, by bit. See pharos_hud_fx_off(). */
        const uint32_t m = (argc >= 3) ? (uint32_t)strtoul(argv[2], NULL, 0) : 0u;
        pharos_hud_fx_off(m);
        printf("fx: off-mask 0x%02x (1 ping, 2 sweep, 4 pop, 8 glance, 16 float, 32 dip, 64 glide, 128 arcs, 256 ticks; 0 = all on)\n",
               (unsigned)m);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "hold") == 0) {
        /* `screen hold [0-1000]`: the hold ring stopped there, or played. */
        const int v = (argc >= 3) ? (int)strtol(argv[2], NULL, 10) : -1;
        if (!pharos_bsp_display_lock(500)) {
            printf("the display is busy\n");
            return 1;
        }
        pharos_hud_hold_show(v);
        pharos_bsp_display_unlock();
        printf("hold ring: %s\n", v < 0 ? "playing" : "stopped there; `screen hold 0` clears it");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "splash") == 0) {
        /* `screen splash [seconds]`: the boot screen again, to look at. */
        const unsigned s = (argc >= 3) ? (unsigned)strtoul(argv[2], NULL, 10) : 0u;
        pharos_ui_splash_replay(s * 1000u);
        printf("splash: showing it again%s\n", s ? "" : " for as long as at boot");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "colour") == 0) {
        if (!pharos_bsp_display_lock(500)) {
            printf("could not take the LVGL lock - the display task is not running\n");
            return 1;
        }
        pharos_hud_colourbars();
        pharos_bsp_display_unlock();
        printf("colour bars pushed. Top to bottom the patches are LABELLED:\n");
        printf("  RED  GREEN  BLUE  YELLOW  WHITE  BLACK\n");
        printf("If a patch does not match its own label, the panel's channel\n");
        printf("order is wrong - tell me which label showed which colour.\n");
        printf("Run 'screen test' to go back, or switch lenses.\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "test") == 0) {
        if (!pharos_bsp_display_lock(500)) {
            printf("could not take the LVGL lock - the display task is not running\n");
            return 1;
        }
        pharos_hud_create();
        const struct pharos_hud_card t = {
            .kicker = "SCREEN TEST",
            .rgb = 0x3DDC84,
            .title = "Pixels work",
            .when = "pushed from the console",
            .explain = "If you can read this, the panel, the font and the "
                       "paint path are all working.",
            .hint = "hold: home",
        };
        pharos_hud_card(&t);
        pharos_bsp_display_unlock();
        printf("test pattern pushed - look at the panel\n");
        return 0;
    }
    pharos_bsp_brightness(on ? 255 : 0);
    printf("brightness %s\n", on ? "100%" : "0%");
    return 0;
}

/* `rotate` - which way is up on a round device is the operator's call. */
int cli_rotate(int argc, char **argv)
{
    if (argc < 2) {
        printf("rotation is %d degrees; usage: rotate <0|90|180|270>\n",
               pharos_bsp_rotation());
        return 0;
    }
    const int deg = atoi(argv[1]);
    if (!pharos_bsp_rotate(deg)) {
        printf("rotate takes 0, 90, 180 or 270\n");
        return 1;
    }
    printf("rotated to %d degrees (saved - it will come back this way)\n", deg);
    return 0;
}

/* Drive the screen exactly as a finger would.
 *
 * The touch zones are the only way to reach several views, which made them the
 * only paths that could not be exercised without a hand on the glass - and so
 * the only ones whose bugs reached the operator first. This files the SAME
 * intent the touch callback files, applied by the same UI task on the same
 * tick, so what is tested here is what a tap actually does. */
int cli_nav(int argc, char **argv)
{
    if (argc < 2) {
        printf("nav <detail|next|prev|select|home|down|up|left|right>\n");
        return 1;
    }
    const char *w = argv[1];
    pharos_nav_t n;
    if (strcmp(w, "detail") == 0)      n = PHAROS_NAV_DETAIL;
    else if (strcmp(w, "next") == 0)   n = PHAROS_NAV_NEXT;
    else if (strcmp(w, "prev") == 0)   n = PHAROS_NAV_PREV;
    else if (strcmp(w, "select") == 0) n = PHAROS_NAV_SELECT;
    else if (strcmp(w, "home") == 0)   n = PHAROS_NAV_HOME;
    else if (strcmp(w, "down") == 0)   n = PHAROS_NAV_PULL_DOWN;  /* swipe down */
    else if (strcmp(w, "up") == 0)     n = PHAROS_NAV_PUSH_UP;    /* swipe up   */
    else if (strcmp(w, "left") == 0)   n = PHAROS_NAV_SWIPE_NEXT; /* swipe left */
    else if (strcmp(w, "right") == 0)  n = PHAROS_NAV_SWIPE_PREV; /* swipe right */
    else if (strcmp(w, "action") == 0) n = PHAROS_NAV_ACTION;     /* a face's button */
    else {
        printf("unknown direction: %s\n", w);
        return 1;
    }
    pharos_ui_request_nav(n);
    printf("nav %s filed\n", w);
    return 0;
}

/* `tap` - touch a detail row, as a finger would. */
int cli_tap(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: tap <0-%u>\n", PHAROS_HUD_ROWS - 1u);
        return 1;
    }
    const int r = atoi(argv[1]);
    if (r < 0 || r >= (int)PHAROS_HUD_ROWS) {
        printf("row out of range (0-%u)\n", PHAROS_HUD_ROWS - 1u);
        return 1;
    }
    pharos_ui_tap_row((unsigned)r);
    printf("tap row %d filed\n", r);
    return 0;
}

/* `guide` - replay the first-run tour. */
int cli_guide(int argc, char **argv)
{
    (void)argc; (void)argv;
    pharos_ui_guide_start();
    printf("guide: replaying from step 1\n");
    printf("  each step waits for its own gesture; next and prev walk it, a hold on step 1 skips it\n");
    return 0;
}
