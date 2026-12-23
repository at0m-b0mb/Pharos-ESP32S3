/* Pharos - board bring-up over the Waveshare managed BSP.
 *
 * Three build paths:
 *
 *   - HOST: no hardware (test/host). Stub.
 *   - TARGET with CONFIG_PHAROS_HAS_VENDOR_BSP=y (the DEFAULT): drives the real
 *     panel through the Waveshare component, exactly as their own LVGL example
 *     does. This is what makes the screen light up.
 *   - TARGET with the flag off: compiles and links with a simulated board, for
 *     CI or for bringing the logic up on a bare module with no panel attached.
 *
 * The vendor API, taken from Waveshare's examples/esp-idf/02_lvgl_demo_v9:
 *
 *     bsp_display_start();      // panel + touch + LVGL, all of it
 *     bsp_display_lock(-1);     // take the LVGL mutex before touching widgets
 *     ... lv_* calls ...
 *     bsp_display_unlock();
 *
 * bsp_display_start() spins up the BSP's own LVGL task, so every widget call
 * anywhere in Pharos must be bracketed by that lock. pharos_bsp_display_lock()
 * below is the single place that is expressed, so the rest of the firmware
 * never has to know whose mutex it is.
 */
/* sdkconfig.h FIRST, and this is not a style preference.
 *
 * The #if chain below tests CONFIG_PHAROS_HAS_VENDOR_BSP. ESP-IDF does not
 * force-include sdkconfig.h; a translation unit only sees CONFIG_* macros once
 * something has included it. Every ESP header in this file is included INSIDE
 * one of the branches - i.e. after the test has already been evaluated - so
 * without this line the macro is undefined at that moment, !defined() is true,
 * and the SIMULATED board path is compiled regardless of what sdkconfig says.
 *
 * That is exactly what shipped from v1.4.0 to v1.7.0: the flag was set to y,
 * the build honoured it everywhere except here, and the panel was never
 * touched. tools/check_display.sh now fails the build if the simulated path
 * ends up in a release image. */
#include "sdkconfig.h"

#include "pharos_bsp.h"
#include "pharos_power.h"

#include "board_pins.h"

#if defined(PHAROS_HOST)

static pharos_bsp_status_t s_last;
bool pharos_bsp_init(pharos_bsp_status_t *out) { (void)out; return false; }
void pharos_bsp_last_status(pharos_bsp_status_t *out) { if (out) *out = s_last; }
bool pharos_bsp_battery(pwr_battery_t *out) { (void)out; return false; }
void pharos_bsp_brightness(uint8_t level) { (void)level; }
/* No IMU off the real board. ABSENT, not STILL: pharos_motion.h explains why
 * "nothing is measuring" must never be reported as "nothing is moving". */
bool pharos_bsp_imu_present(void) { return false; }
bool pharos_bsp_imu_read(int32_t *x, int32_t *y, int32_t *z)
{
    (void)x; (void)y; (void)z;
    return false;
}
bool pharos_bsp_rotate(int degrees) { (void)degrees; return false; }
int pharos_bsp_rotation(void) { return 0; }
bool pharos_bsp_orientation(int16_t *p, int16_t *r) { (void)p; (void)r; return false; }
bool pharos_bsp_display_lock(int timeout_ms) { (void)timeout_ms; return false; }
void pharos_bsp_dip(void) { }
void pharos_bsp_fade_out(uint32_t ms) { (void)ms; }
void pharos_bsp_breath(void) { }
void pharos_bsp_refresh_stats(uint32_t *max_ms, uint32_t *slow, uint32_t *frames)
{
    if (max_ms) *max_ms = 0;
    if (slow) *slow = 0;
    if (frames) *frames = 0;
}
void pharos_bsp_display_unlock(void) {}

#elif !defined(CONFIG_PHAROS_HAS_VENDOR_BSP)

/* Target build, simulated board: compiles and links for ESP32-S3 with no panel
 * driven. Used by CI and by anyone bringing the logic up on a bare module. */
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "bsp";
static pharos_bsp_status_t s_last;

bool pharos_bsp_init(pharos_bsp_status_t *out)
{
    pharos_bsp_status_t st;
    memset(&st, 0, sizeof(st));
    st.display_ok = false; /* honest: no panel is being driven */
    st.touch_ok = false;
    st.pmu_ok = true;
    st.rtc_present = PHAROS_BOARD_HAS_DISCRETE_RTC ? true : false;
    st.sd_present = PHAROS_BOARD_HAS_SD ? true : false;
    st.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    st.disp_result = PHAROS_DISP_UNTRIED;
    ESP_LOGW(TAG, "vendor BSP disabled - simulated board, screen will stay dark. "
                  "psram_free=%uKB", (unsigned)(st.psram_free / 1024));
    s_last = st;
    if (out) {
        *out = st;
    }
    return true;
}

void pharos_bsp_last_status(pharos_bsp_status_t *out) { if (out) *out = s_last; }

bool pharos_bsp_battery(pwr_battery_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->present = false;
    out->capacity_mah = PHAROS_BOARD_BATTERY_MAH;
    return false;
}

void pharos_bsp_brightness(uint8_t level) { (void)level; }
/* No IMU off the real board. ABSENT, not STILL: pharos_motion.h explains why
 * "nothing is measuring" must never be reported as "nothing is moving". */
bool pharos_bsp_imu_present(void) { return false; }
bool pharos_bsp_imu_read(int32_t *x, int32_t *y, int32_t *z)
{
    (void)x; (void)y; (void)z;
    return false;
}
bool pharos_bsp_orientation(int16_t *p, int16_t *r)
{
    if (p) *p = 0;
    if (r) *r = 0;
    return false;
}
bool pharos_bsp_display_lock(int timeout_ms) { (void)timeout_ms; return false; }
void pharos_bsp_dip(void) { }
void pharos_bsp_fade_out(uint32_t ms) { (void)ms; }
void pharos_bsp_breath(void) { }
void pharos_bsp_refresh_stats(uint32_t *max_ms, uint32_t *slow, uint32_t *frames)
{
    if (max_ms) *max_ms = 0;
    if (slow) *slow = 0;
    if (frames) *frames = 0;
}
void pharos_bsp_display_unlock(void) {}

#else /* CONFIG_PHAROS_HAS_VENDOR_BSP - the real panel */

#include <string.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
/* esp_lv_adapter_start() - the step the vendor skips when touch fails. It is
 * pulled in transitively by the board header, but name it so the dependency
 * is visible rather than accidental. */
#include "esp_lv_adapter.h"
#include "driver/i2c_master.h"
#include "nvs.h"

static const char *TAG = "bsp";

static pharos_bsp_status_t s_last;

/* Defined below, next to the rest of the rotation handling; called from
 * pharos_bsp_init() once the panel is confirmed up. */
static void rotation_restore(void);

/* ---- draw buffers in INTERNAL RAM -----------------------------------
 *
 * THE PANEL DROPPING FRAMES, AND WHY IT ONLY EVER HAPPENED WHILE NAVIGATING.
 *
 *     panel_io_spi_tx_color(395): spi transmit (queue) color failed
 *     panel_co5300_draw_bitmap(292): send color data failed
 *     esp_lvgl:bridge_v9: Draw bitmap failed: ESP_ERR_NO_MEM
 *
 * A rendered frame that never reaches the glass, which from the outside is a
 * screen that tears, stalls and shows stale content - reported, accurately, as
 * "screen glitches".
 *
 * It is NOT the transaction queue. esp_lcd calls spi_device_queue_trans() with
 * portMAX_DELAY, so a full queue BLOCKS; it cannot return this error. The
 * failure is one layer further down. The vendor BSP puts LVGL's draw buffers
 * in PSRAM, and the SPI master cannot always DMA straight out of PSRAM - when
 * the source is not cache-line aligned in BOTH address and length it allocates
 * a bounce buffer, the size of the whole transfer, from INTERNAL DMA-capable
 * RAM, and copies through it. LVGL flushes whatever rectangle happens to be
 * dirty, so those lengths are arbitrary and almost every flush bounces.
 *
 * Internal RAM is the scarce one on this board. Bringing the Wi-Fi driver up
 * or down allocates tens of kilobytes of it at once - dynamic rx buffers,
 * static rx buffers at 1600 bytes each, tx buffers, the driver task stack -
 * and Pharos tears the radio down and back up on EVERY lens change. So while
 * the operator taps through the dial, the bounce buffer loses a race against
 * the Wi-Fi driver and the frame is dropped.
 *
 * That is not a theory. Of 207 dropped frames captured from the device while
 * the dial was being navigated by hand, 193 - ninety-three percent - fell
 * within 400 ms of a radio init or deinit, and none at all appeared while a
 * lens simply ran. Switching lenses slowly from the console never reproduced
 * it, which is exactly why this survived the earlier testing.
 *
 * The fix is to stop needing a bounce buffer at all. Draw buffers allocated in
 * internal DMA-capable RAM are a legal DMA source as they are, so the flush
 * goes straight out of them: no allocation on the flush path, nothing to fail,
 * and nothing Wi-Fi can take away.
 *
 * The cost is internal RAM, so the size is negotiated rather than assumed: try
 * a comfortable buffer, fall back through smaller ones, and if none of them
 * fit keep the vendor's PSRAM pair rather than leaving the display worse off.
 * Fewer rows only means more transfers per repaint, and transfers are cheap -
 * it is the ALLOCATION that was failing.
 *
 * The vendor's PSRAM buffers stay allocated; LVGL does not own them and there
 * is no supported way to hand them back. That leaks about 93 KB of PSRAM once,
 * at boot, out of roughly 6 MB - deliberately, and far cheaper than forking a
 * managed component. */
static void display_buffers_to_internal(lv_display_t *disp)
{
    if (!disp) {
        return;
    }
    /* Descending ladder. 466 px * 2 bytes = 932 bytes a row.
     *
     * THE TOP OF THIS LADDER CAME DOWN FROM 24 ROWS, AND THE RADIO IS WHY.
     *
     * A pair of 24-row buffers is 44 KB of the scarcest memory on the chip.
     * That was affordable until the HALO front page added widgets, and then
     * it was not: the Wi-Fi driver could no longer allocate its static RX
     * buffers, logged `malloc buffer fail` and `Expected to init 10 rx
     * buffer, actual is 0`, and EVERY Wi-Fi lens in the rotation refused to
     * start. The screen was perfect and the device had stopped listening.
     *
     * Ten rows costs 18 KB for the pair, against 44 KB at twenty-four, and
     * gives 26 KB straight back to the driver that needs it.
     * It buys nothing worse than more transfers per repaint, which was never
     * the problem - these buffers are in internal RAM precisely so the SPI
     * master never needs a bounce buffer, and without a bounce buffer there
     * is no allocation on the flush path that can fail.
     *
     * The ordering principle, written down because it will come up again:
     * THE DISPLAY MAY NOT OUTBID THE RADIO. Nothing drawn on this glass is
     * worth more than the thing it is drawn about. */
    static const int rows[] = { 10, 8, 6 };

    const size_t before =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);

    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
        const size_t bytes = (size_t)BSP_LCD_H_RES * (size_t)rows[i] * 2u;
        /* THE RESERVE EXISTS BECAUSE THE BLUETOOTH CONTROLLER DOES.
         *
         * Moving the draw buffers into internal RAM fixed the dropped frames,
         * and then took 87 KB of the scarcest memory on the chip to do it. The
         * BLE controller wants a large contiguous block of the same memory,
         * and Vigil is the only lens that starts it - so nothing noticed until
         * that one lens was opened, at which point:
         *
         *     BLE_INIT: Malloc failed
         *     BLE assert emi.c 164
         *     Guru Meditation Error: Core 0 panic'ed (Interrupt wdt timeout)
         *
         * A display optimisation that silently breaks a detector is a bad
         * trade at any frame rate. The reserve is large enough for the
         * controller, the audio codec and the Wi-Fi driver together, and the
         * buffers shrink to fit around them.
         *
         * The number was raised again after Vigil finally ran: with the Wi-Fi
         * sniffer AND the BLE observer both up - which only Vigil does -
         * internal free fell to 19 KB, under the threshold this firmware's own
         * System screen paints red. Nothing had failed yet, and waiting for it
         * to would have been a poor way to find out.
         *
         * That costs nothing worth having. These buffers live in internal RAM
         * precisely so the SPI master never needs a bounce buffer, and without
         * a bounce buffer there is no allocation on the flush path to fail -
         * so a smaller buffer only means more transfers per repaint, and
         * transfers were never the problem. */
        /* THE RESERVE STAYS AT 140 KB, AND RAISING IT WAS A MISTAKE WORTH
         * RECORDING.
         *
         * Pushing it to 160 looked like the same kind of fix as shrinking
         * the buffers and is the opposite of one. This ladder runs at BSP
         * init, long before the widget tree exists, so `before` is the same
         * number it always was - about 186 KB - and the only thing a higher
         * reserve can do is make every rung unaffordable. Every rung was,
         * so the function fell through to its warning and left the vendor's
         * PSRAM buffers in place.
         *
         * That is the configuration this whole function exists to avoid. A
         * PSRAM source whose transfer length is not 64-byte aligned gets
         * bounced through an internal copy of the WHOLE transfer, and the
         * glass filled with `Draw bitmap failed: ESP_ERR_NO_MEM`.
         *
         * Shrinking the buffers gives memory back. Refusing to allocate
         * them does not - it hands the same memory to a bounce buffer on
         * the flush path, where it can fail. */
        if (before < bytes + 140u * 1024u) {
            continue;
        }
        /* ONE BUFFER, NOT TWO.
         *
         * Double buffering lets LVGL render the next strip while the last
         * one is still going out over SPI. That is worth having when the
         * memory is spare and it is not spare here: the second buffer is
         * nine kilobytes of the only pool the Wi-Fi driver can initialise
         * from, and without those nine kilobytes lenses intermittently
         * logged `esp_wifi_init failed: ESP_ERR_NO_MEM` and did not run.
         *
         * The trade is honest and small. In PARTIAL mode each strip is 466
         * by 10 pixels, the flush is a single DMA transfer out of internal
         * RAM with no bounce, and the render of the next strip waits for it.
         * What that costs is throughput on a full-screen repaint, and full
         * -screen repaints are exactly what this design system spent its
         * effort eliminating - a steady reading invalidates nothing at all.
         *
         * What it buys is a radio that starts every time. The display may
         * not outbid the radio. */
        void *b1 = heap_caps_aligned_alloc(64, bytes,
                                           MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (!b1) {
            continue;
        }
        lv_display_set_buffers(disp, b1, NULL, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
        ESP_LOGI(TAG,
                 "draw buffer: 1 x %ux%u in INTERNAL DMA RAM (%u KB); "
                 "flushes no longer bounce, so a busy radio cannot drop a frame. "
                 "internal free %u -> %u KB",
                 (unsigned)BSP_LCD_H_RES, (unsigned)rows[i],
                 (unsigned)(bytes / 1024), (unsigned)(before / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
                                                    MALLOC_CAP_DMA) / 1024));
        return;
    }
    ESP_LOGW(TAG, "not enough internal DMA RAM for draw buffers (%u KB free) - "
                  "keeping the vendor's PSRAM pair; expect dropped frames while "
                  "the radio restarts", (unsigned)(before / 1024));
}

/* ---- bringing the panel up dark ----------------------------------------
 *
 * THE WHITE FLASH AT BOOT, AND WHERE IT REALLY CAME FROM.
 *
 * bsp_display_start() looks like the obvious call and it lights the panel
 * twice with nothing drawn on it:
 *
 *   - the panel's own start-up commands, inside bsp_display_new(), set
 *     brightness to 0xFF and switch the display on. What it shows is whatever
 *     its memory woke up holding, at full emission, for as long as the touch
 *     controller then takes to answer;
 *   - then LVGL's task starts and its first frame is the stock screen of the
 *     stock light theme: white, until somebody builds something else.
 *
 * Turning the brightness down after bsp_display_start() returned (the first
 * attempt at this) was too late for both: it shortened the flash from two and
 * a half seconds to a blink, which the owner still saw.
 *
 * Nothing between those steps can be reached through the one call, so the
 * same steps are done here, from the vendor's public pieces, in an order that
 * never shows an undrawn panel:
 *
 *   1. LVGL and the adapter are initialised (no task yet).
 *   2. The panel is brought up - and its brightness is zeroed in the next
 *      statement, a fraction of a millisecond after its own display-on.
 *   3. The display is registered and its screen is made black. No lock: the
 *      task that would contend for it does not exist yet.
 *   4. Touch. A touch controller that does not answer no longer takes the
 *      display with it, which is what the old "repair" path was for.
 *   5. The task starts, and draws that black screen as its first frame.
 *   6. Only when LVGL reports the frame is out is the light turned up.
 *
 * The rounding rule is the panel's, not a preference: the CO5300 wants every
 * window to start on an even coordinate and end on an odd one. */
static void display_rounder_cb(lv_event_t *e)
{
    lv_area_t *area = (lv_area_t *)lv_event_get_param(e);
    area->x1 &= ~1;
    area->y1 &= ~1;
    area->x2 |= 1;
    area->y2 |= 1;
}

static volatile bool s_first_frame_out;

static void display_first_frame_cb(lv_event_t *e)
{
    (void)e;
    s_first_frame_out = true;
}

/* HOW LONG LVGL HOLDS THE DISPLAY, MEASURED.
 *
 * LVGL draws and sends a frame with its lock held, and the UI task's paint
 * waits PHAROS_PAINT_LOCK_MS for that lock and gives up. So one long frame is
 * one missed paint, and until now the only evidence of which frame was long
 * was the miss itself. These two callbacks time every refresh: the longest,
 * how many ran past fifty milliseconds, and how many there were. Read and
 * cleared by pharos_bsp_refresh_stats(), which the UI's heartbeat prints. */
static uint32_t s_refr_t0;
static volatile uint32_t s_refr_max_ms, s_refr_slow, s_refr_n;

/* THE DIP: A PAGE IS CHANGED IN THE DARK.
 *
 * The gauge above put a number on something that could be seen: a whole page
 * takes two to three hundred milliseconds to draw, and it goes to the glass a
 * ten-line strip at a time, so every change of page was watched arriving from
 * the top of the screen to the bottom. Drawing it faster is not on offer -
 * the drawing is deliberately the lowest-priority work on the device, behind
 * both radios.
 *
 * An AMOLED's brightness is its emission, and setting it is one short
 * command. So the page is changed with the light out:
 *
 *   armed    the interface has just swapped pages (pharos_bsp_dip(), called
 *            with the display lock held, so no frame is half drawn)
 *   dark     LVGL is about to draw the frame that holds the change: the
 *            brightness goes to nought first, in LVGL's own task, so the
 *            command and the pixels go down the one bus in order
 *   lit      that frame has been handed to the panel, and the brightness
 *            goes back to where it was
 *
 * AND IT COMES BACK AS A FADE, WHICH TOOK TWO TRIES.
 *
 * The first version faded up over 150 ms with an LVGL animation, and at boot
 * the page was lit 611 ms after it went dark, having been drawn in 205: an
 * animation only advances between frames, and the frames after a page
 * change were the heaviest there are (the keeper springing in is a scaled
 * image, redrawn every frame). The second version gave up and cut back to
 * full brightness in one step - and the owner, looking at the glass, saw
 * exactly what that is: the splash, a flash of black, the home page.
 *
 * So it fades again, and what was in its way has gone instead: a page that
 * arrives in the dark arrives complete (see page_show() - no spring, no
 * headline fading up behind the brightness doing the same job), which makes
 * the dark frame shorter and leaves the frames after it light enough for
 * the fade to run. pharos_bsp_fade_out() is the other half, for a change
 * that is in no hurry: the splash dims away before the home page is drawn.
 *
 * The operator's level (and the screen saver's) is remembered here and is
 * where a fade ends; a change to it made mid-dip waits for the end rather
 * than lighting half a page. An arming that no frame follows inside
 * PHAROS_DIP_ARM_MS is forgotten, and a fade-out that no page change
 * follows comes back by itself after PHAROS_DIP_RESCUE_MS: neither can
 * leave the panel dark.
 *
 * THE OLD PAGE GOES OUT AS A CUT, AND THAT WAS TRIED THE OTHER WAY.
 *
 * v4.6.0 dimmed the old page away over 90 ms first, holding LVGL's refresh
 * back for that long so the new page could not arrive under it, and shaped
 * the fade up for the eye (squared). It read well on paper - a cut followed
 * by a fade is half a transition - and on the glass it was a blink: 90 ms
 * in which a touch changed nothing, then a fade up that spent its first
 * third looking black. Measured on the board, touch to a lit page went
 * from about 300 ms to about 420, and the part of it that looks black from
 * about 130 ms to about 250. The owner, looking at both, preferred the cut.
 *
 * So: the light goes out in one command on the frame that carries the
 * change, the page is drawn in the dark, and it comes back over
 * PHAROS_DIP_FADE_MS fastest at the start - a page that is ready should be
 * seen at once and settle, not creep up. Nothing is held back and a touch
 * costs no wait. What the dark costs is the time the page takes to draw,
 * and making that shorter is the only honest way to make this better.
 *
 * A FADE THAT IS IN NO HURRY IS SHAPED FOR THE EYE. The panel's brightness
 * command is taken to be linear in light (not measured: there is no
 * photometer here) and the eye is not: half the light looks like three
 * quarters. The splash dimming away and the breath are squared
 * (dip_shape()), which is near enough the inverse, so equal steps look
 * equal. The page's arrival is not: see above. */
/* 120, down from 160: the owner asked for the change of page to be quicker
 * still (2026-12-04). It is the one part of a page change that is chosen
 * rather than paid; shorter than about 100 and it stops reading as a fade
 * and starts reading as the blink the cut was. */
#define PHAROS_DIP_FADE_MS   120u
#define PHAROS_DIP_ARM_MS    120u
#define PHAROS_DIP_RESCUE_MS 700u
enum { DIP_NONE = 0, DIP_ARMED, DIP_DARK, DIP_FADING, DIP_OUT, DIP_BREATH };
static volatile uint8_t s_dip;
static volatile uint8_t s_level = 255u; /* 0..255, what the panel should be at */
static uint32_t s_dip_armed_tick, s_dip_dark_tick, s_dip_drawn_ms;
static int s_panel_pct = -1;
static bool s_dip_shaped;      /* this fade is squared: see dip_shape() */

/* A level asked for from another task that could not have the display then
 * (pharos_bsp_brightness). The next frame takes it. */
static volatile bool s_level_owed;

static void panel_level(unsigned level)
{
    const int pct = (int)((level * 100u) / 255u);
    if (pct != s_panel_pct) {
        s_panel_pct = pct;
        bsp_display_brightness_set(pct);
    }
}

/* 0..255 of the way through a fade, to 0..255 of the light: squared, so
 * equal steps of the fade look like equal steps. Ends where it should at
 * both ends, and never goes back. */
static unsigned dip_shape(unsigned v)
{
    if (v > 255u) v = 255u;
    return (v * v + 127u) / 255u;
}

static void dip_fade_cb(void *var, int32_t v)
{
    (void)var;
    const unsigned u = (unsigned)(v < 0 ? 0 : (v > 255 ? 255 : v));
    panel_level(((unsigned)s_level * (s_dip_shaped ? dip_shape(u) : u)) / 255u);
}

static void dip_done_cb(lv_anim_t *a)
{
    (void)a;
    if (s_dip == DIP_FADING) {
        ESP_LOGI(TAG, "page change: drawn in the dark in %u ms, lit again %u ms after it went out",
                 (unsigned)s_dip_drawn_ms, (unsigned)lv_tick_elaps(s_dip_dark_tick));
    } else if (s_dip == DIP_OUT) {
        ESP_LOGW(TAG, "dimmed for a page change that never came - lit again");
    }
    s_dip = DIP_NONE;
    panel_level(s_level);
}

static void dip_fade_up(uint32_t delay_ms)
{
    s_dip_shaped = false;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, (void *)&s_dip);
    lv_anim_set_exec_cb(&a, dip_fade_cb);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_delay(&a, delay_ms);
    lv_anim_set_duration(&a, PHAROS_DIP_FADE_MS);
    /* Fastest at the start, and not squared: most of the light is back in
     * the first third. */
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, dip_done_cb);
    /* Not applied until its delay is over: the rescue must not light the
     * panel the instant it is queued. */
    lv_anim_set_early_apply(&a, delay_ms == 0u);
    lv_anim_start(&a);
}

static void dip_out_done_cb(lv_anim_t *a)
{
    (void)a;
    /* Dark, and waiting for the page change this was for. If it never
     * comes, come back anyway. */
    if (s_dip == DIP_OUT) {
        dip_fade_up(PHAROS_DIP_RESCUE_MS);
    }
}

void pharos_bsp_fade_out(uint32_t ms)
{
    if (s_dip != DIP_NONE) {
        return;
    }
    s_dip = DIP_OUT;
    s_dip_shaped = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, (void *)&s_dip);
    lv_anim_set_exec_cb(&a, dip_fade_cb);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_duration(&a, ms ? ms : 1u);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, dip_out_done_cb);
    lv_anim_start(&a);
}

void pharos_bsp_dip(void)
{
    if (s_dip == DIP_BREATH) {
        /* A page change may interrupt a breath: the breath is dropped and
         * the frame that carries the change goes dark from wherever the
         * light was. */
        lv_anim_delete((void *)&s_dip, dip_fade_cb);
    }
    s_dip_armed_tick = lv_tick_get();
    s_dip = DIP_ARMED;
}

/* A BREATH. The panel dims a little and comes back, once, when what the
 * page says has changed in place (the home verdict going from calm to
 * warned, or back). The change itself is a recolour of something large and
 * is on the glass in one frame; fading the colour would mean redrawing that
 * large thing for every step. Moving the brightness costs one command a
 * step and no pixels, and it tells the eye the same thing: look, this is
 * new. It never interrupts a page change, and a page change may interrupt
 * it. */
#define PHAROS_BREATH_DOWN_MS 130u
#define PHAROS_BREATH_UP_MS   260u
#define PHAROS_BREATH_LOW     190  /* of 255 through the fade: about 55 % light */

static void dip_breath_done_cb(lv_anim_t *a)
{
    (void)a;
    if (s_dip == DIP_BREATH || s_dip == DIP_FADING) {
        s_dip = DIP_NONE;
    }
    if (s_dip == DIP_NONE) panel_level(s_level);
}

void pharos_bsp_breath(void)
{
    if (s_dip != DIP_NONE || s_panel_pct <= 0) {
        return;
    }
    s_dip = DIP_BREATH;
    s_dip_shaped = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, (void *)&s_dip);
    lv_anim_set_exec_cb(&a, dip_fade_cb);
    lv_anim_set_values(&a, 255, PHAROS_BREATH_LOW);
    lv_anim_set_duration(&a, PHAROS_BREATH_DOWN_MS);
    lv_anim_set_reverse_duration(&a, PHAROS_BREATH_UP_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_completed_cb(&a, dip_breath_done_cb);
    lv_anim_start(&a);
}

static void display_refr_start_cb(lv_event_t *e)
{
    (void)e;
    s_refr_t0 = lv_tick_get();
    if (s_level_owed && s_dip == DIP_NONE) {
        s_level_owed = false;
        s_panel_pct = -1;
        panel_level(s_level);
    }
    if (s_dip == DIP_ARMED) {
        if (lv_tick_elaps(s_dip_armed_tick) > PHAROS_DIP_ARM_MS) {
            /* Whatever this frame is, it is not the page change. A fade
             * already under way is left to finish. */
            if (lv_anim_get((void *)&s_dip, dip_fade_cb)) {
                s_dip = DIP_FADING;
            } else {
                s_dip = DIP_NONE;
                panel_level(s_level);
            }
            return;
        }
        lv_anim_delete((void *)&s_dip, dip_fade_cb);
        panel_level(0);
        s_dip_dark_tick = lv_tick_get();
        s_dip = DIP_DARK;
    }
}

static void display_refr_ready_cb(lv_event_t *e)
{
    (void)e;
    const uint32_t ms = lv_tick_elaps(s_refr_t0);
    if (ms > s_refr_max_ms) s_refr_max_ms = ms;
    if (ms > 50u) s_refr_slow++;
    if (ms > 0u) s_refr_n++;
    if (s_dip == DIP_DARK) {
        s_dip_drawn_ms = lv_tick_elaps(s_dip_dark_tick);
        s_dip = DIP_FADING;
        dip_fade_up(0);
    }
}

static lv_display_t *display_start_dark(bool *touch_ok)
{
    *touch_ok = false;

    const esp_lv_adapter_config_t adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    if (esp_lv_adapter_init(&adapter_cfg) != ESP_OK) {
        ESP_LOGE(TAG, "the LVGL adapter would not initialise");
        return NULL;
    }

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_io_handle_t io = NULL;
    const bsp_display_config_t panel_cfg = {
        .max_transfer_sz = BSP_LCD_H_RES * BSP_LCD_V_RES * BSP_LCD_BITS_PER_PIXEL / 8,
    };
    if (bsp_display_new(&panel_cfg, &panel, &io) != ESP_OK || panel == NULL) {
        ESP_LOGE(TAG, "the panel did not come up - check the QSPI wiring and "
                      "that this really is a 1.75C board");
        return NULL;
    }
    bsp_display_brightness_set(0); /* step 2: dark before anything else */

    const esp_lv_adapter_display_config_t disp_cfg = {
        .panel = panel,
        .panel_io = io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = 50,
            .use_psram = true,
            .enable_ppa_accel = false,
            .require_double_buffer = true,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *disp = esp_lv_adapter_register_display(&disp_cfg);
    if (disp == NULL) {
        ESP_LOGE(TAG, "the panel never registered with LVGL");
        return NULL;
    }
    lv_display_add_event_cb(disp, display_rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

    /* Before anything is drawn: move the draw buffers into internal DMA RAM
     * so a flush never has to allocate. */
    display_buffers_to_internal(disp);

    /* The black the face is drawn on, before the face exists. */
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    if (scr != NULL) {
        lv_obj_set_style_bg_color(scr, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
    }
    s_first_frame_out = false;
    lv_display_add_event_cb(disp, display_first_frame_cb, LV_EVENT_REFR_READY, NULL);
    lv_display_add_event_cb(disp, display_refr_start_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(disp, display_refr_ready_cb, LV_EVENT_REFR_READY, NULL);

    const bsp_display_cfg_t touch_board_cfg = {
        .touch_flags = { .swap_xy = 0, .mirror_x = 1, .mirror_y = 1 },
    };
    esp_lcd_touch_handle_t tp = NULL;
    if (bsp_touch_new(&touch_board_cfg, &tp) == ESP_OK && tp != NULL) {
        const esp_lv_adapter_touch_config_t touch_cfg =
            ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(disp, tp);
        *touch_ok = esp_lv_adapter_register_touch(&touch_cfg) != NULL;
    }
    if (!*touch_ok) {
        ESP_LOGW(TAG, "the touch controller did not answer - carrying on "
                      "without it; the console and the BOOT button still work");
    }

    const esp_err_t started = esp_lv_adapter_start();
    if (started != ESP_OK) {
        ESP_LOGE(TAG, "the LVGL task would not start: %s", esp_err_to_name(started));
        return NULL;
    }

    /* Step 6. Bounded: a panel that never reports a frame is lit anyway,
     * because a dark panel is indistinguishable from a broken one and a
     * flash is the smaller fault. */
    unsigned waited_ms = 0;
    while (!s_first_frame_out && waited_ms < 800u) {
        vTaskDelay(pdMS_TO_TICKS(10));
        waited_ms += 10u;
    }
    if (bsp_display_lock(200) == ESP_OK) {
        lv_display_remove_event_cb_with_user_data(disp, display_first_frame_cb, NULL);
        bsp_display_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(30)); /* the last strip is still on the wire */
    ESP_LOGI(TAG, "first frame %s after %u ms - lighting the panel",
             s_first_frame_out ? "out" : "NOT reported", waited_ms);
    return disp;
}

void pharos_bsp_refresh_stats(uint32_t *max_ms, uint32_t *slow, uint32_t *frames)
{
    if (max_ms) *max_ms = s_refr_max_ms;
    if (slow) *slow = s_refr_slow;
    if (frames) *frames = s_refr_n;
    s_refr_max_ms = 0;
    s_refr_slow = 0;
    s_refr_n = 0;
}

/* Set once the panel and its LVGL adapter exist. Until then - and for ever,
 * if they never do - pharos_bsp_display_lock() refuses rather than reach
 * into an adapter that was not made. */
static bool s_display_up;

bool pharos_bsp_init(pharos_bsp_status_t *out)
{
    pharos_bsp_status_t st;
    memset(&st, 0, sizeof(st));

    /* See display_start_dark() for why this is not bsp_display_start().
     *
     * THE RETURN VALUE MATTERS. NULL means there is no usable display; a
     * display with touch_ok false is the case the vendor's call used to turn
     * into a black screen (it returned NULL after registering the panel and
     * before lighting it), and is reported as REPAIRED so the log still says
     * which of the two happened. */
    bool touch_ok = false;
    lv_display_t *disp = display_start_dark(&touch_ok);
    s_display_up = (disp != NULL);
    if (disp != NULL) {
        st.disp_result = touch_ok ? PHAROS_DISP_OK : PHAROS_DISP_REPAIRED;
        st.touch_ok = touch_ok;
    } else {
        st.disp_result = PHAROS_DISP_FAILED;
        st.touch_ok = false;
    }

    st.display_ok = (disp != NULL) && (st.disp_result != PHAROS_DISP_FAILED);
    st.pmu_ok = true;
    st.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    st.rtc_present = PHAROS_BOARD_HAS_DISCRETE_RTC ? true : false;
    st.sd_present = PHAROS_BOARD_HAS_SD ? true : false;

    if (disp) {
        st.disp_w = (int16_t)lv_display_get_horizontal_resolution(disp);
        st.disp_h = (int16_t)lv_display_get_vertical_resolution(disp);
    }

    if (st.display_ok) {
        /* On an AMOLED brightness IS emission, so a panel left at zero is
         * indistinguishable from a broken one: whatever happened above, the
         * light comes on here. */
        s_level = 255u;
        s_panel_pct = 100;
        bsp_display_brightness_set(100);
        rotation_restore();
        ESP_LOGI(TAG, "panel %s: %dx%d, touch=%d, psram_free=%uKB",
                 pharos_disp_result_name(st.disp_result),
                 st.disp_w, st.disp_h, st.touch_ok,
                 (unsigned)(st.psram_free / 1024));
    }

    s_last = st;
    if (out) {
        *out = st;
    }
    return st.display_ok;
}

void pharos_bsp_last_status(pharos_bsp_status_t *out) { if (out) *out = s_last; }

bool pharos_bsp_display_lock(int timeout_ms)
{
    /* CRITICAL: bsp_display_lock() wraps esp_lv_adapter_lock(), which returns
     * an esp_err_t - ESP_OK (== 0) means the LVGL mutex was ACQUIRED. Returning
     * that value straight as a bool inverts it: a successful lock reads as
     * false, every caller (the splash that creates the HUD, and every repaint)
     * bails out under `if (!lock)`, and the panel - fully powered, backlight at
     * 100%, LVGL task running - is simply never drawn to. That is the black
     * screen. Compare against ESP_OK so success is true. A negative timeout is
     * the vendor's "wait forever" sentinel, so it is passed through as-is. */
    if (!s_display_up) {
        return false; /* the panel never started: there is no lock to take */
    }
    return bsp_display_lock((uint32_t)timeout_ms) == ESP_OK;
}

void pharos_bsp_display_unlock(void)
{
    /* A brightness that could not be sent when it was asked for
     * (pharos_bsp_brightness) goes now, while the display is still held:
     * a still screen draws no frame for it to ride on, and the interface
     * comes through here ten times a second. */
    if (s_level_owed && s_dip == DIP_NONE) {
        s_level_owed = false;
        s_panel_pct = -1;
        panel_level(s_level);
    }
    bsp_display_unlock();
}

/* ---- AXP2101 -------------------------------------------------------
 *
 * The power-management chip, on the same I2C bus as the touch controller and
 * the IMU, at 0x34. The vendor BSP brings the bus up and hands out a handle
 * but does not talk to the PMU at all, so this does.
 *
 * Everything here is PROBED, never assumed. The chip ID is read first and a
 * wrong answer means the reading is reported ABSENT rather than guessed at -
 * a fabricated battery percentage on a security tool is exactly the kind of
 * small lie that makes an operator stop believing the large truths. The old
 * implementation was honest about this in the only way it could be: it
 * returned false and said so in a comment. Now it can do better.
 *
 * Register map, from the AXP2101 datasheet:
 *   0x00 STATUS1  bit3 = battery present
 *   0x01 STATUS2  bits[6:5] = 0 standby, 1 charging, 2 discharging
 *   0x03 CHIP_ID  = 0x4A on this part
 *   0x30 ADC_EN   bit0 = VBAT channel
 *   0x34/0x35     VBAT, 14-bit, already in millivolts
 *   0xA4 SOC      fuel-gauge percentage, 0..100
 */
#define AXP_ADDR      0x34
#define AXP_REG_ST1   0x00
#define AXP_REG_ST2   0x01
#define AXP_REG_ID    0x03
#define AXP_REG_ADCEN 0x30
#define AXP_REG_VBATH 0x34
#define AXP_REG_SOC   0xA4
#define AXP_CHIP_ID   0x4A

static i2c_master_dev_handle_t s_axp;
static bool s_axp_probed;
static bool s_axp_present;

static bool axp_rd(uint8_t reg, uint8_t *val, size_t n)
{
    if (!s_axp) {
        return false;
    }
    return i2c_master_transmit_receive(s_axp, &reg, 1, val, n,
                                       pdMS_TO_TICKS(50)) == ESP_OK;
}

static bool axp_wr(uint8_t reg, uint8_t val)
{
    if (!s_axp) {
        return false;
    }
    const uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_axp, b, sizeof(b), pdMS_TO_TICKS(50)) == ESP_OK;
}

/* ---- QMI8658 six-axis IMU ------------------------------------------
 *
 * The vendor BSP says BSP_CAPS_IMU 0 and ships no driver, but its own header
 * lists an IMU on the shared bus and the board's documentation names the part.
 * So: probe both of its possible addresses, verify WHO_AM_I, and refuse to
 * report anything if the answer is wrong.
 *
 * That last part matters more here than usual. Something else lives at 0x6A on
 * plenty of boards, and reading a stranger's registers as acceleration would
 * produce a confident stream of numbers that mean nothing - which, fed into
 * the motion engine, would become confident statements about whether somebody
 * walked. An unverified chip is treated as no chip. */
#define QMI_ADDR_LO 0x6A
#define QMI_ADDR_HI 0x6B
#define QMI_REG_WHOAMI 0x00
#define QMI_REG_CTRL1  0x02
#define QMI_REG_CTRL2  0x03
#define QMI_REG_CTRL7  0x08
#define QMI_REG_AX_L   0x35
#define QMI_REG_RESET  0x60
#define QMI_REG_STATUS0 0x2E
#define QMI_WHOAMI_VAL 0x05

static i2c_master_dev_handle_t s_imu;
static bool s_imu_probed;
static bool s_imu_present;

/* Only for the log line below - the engine does its own. */
static int32_t isqrt_i32(int32_t v)
{
    if (v <= 0) {
        return 0;
    }
    int32_t r = 0, b = 1 << 15;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; }
        else            { r >>= 1; }
        b >>= 2;
    }
    return r;
}

static bool imu_rd(uint8_t reg, uint8_t *val, size_t n)
{
    if (!s_imu) {
        return false;
    }
    return i2c_master_transmit_receive(s_imu, &reg, 1, val, n,
                                       pdMS_TO_TICKS(50)) == ESP_OK;
}

static bool imu_wr(uint8_t reg, uint8_t val)
{
    if (!s_imu) {
        return false;
    }
    const uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_imu, b, sizeof(b), pdMS_TO_TICKS(50)) == ESP_OK;
}

static bool imu_try(uint8_t addr)
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        return false;
    }
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_imu) != ESP_OK) {
        return false;
    }
    uint8_t who = 0;
    if (!imu_rd(QMI_REG_WHOAMI, &who, 1) || who != QMI_WHOAMI_VAL) {
        i2c_master_bus_rm_device(s_imu);
        s_imu = NULL;
        return false;
    }
    ESP_LOGI(TAG, "QMI8658 IMU found at 0x%02X", addr);
    return true;
}

static bool s_imu_probing;

static void imu_probe(void)
{
    /* PROBED IS SET AT THE END, NOT THE START.
     *
     * Setting it first published "I have finished probing" while the chip was
     * still being configured, and a caller arriving in that window read
     * s_imu_present as false and concluded there was no IMU. That is exactly
     * what happened on hardware: the sampler task asked during the 200 ms
     * configure, was told there was no sensor, and deleted itself - on a board
     * whose IMU had just been found and was about to work. The log recorded
     * both facts a millisecond apart.
     *
     * The in-progress flag is what stops a second caller starting a parallel
     * probe and adding the I2C device twice. */
    if (s_imu_probed || s_imu_probing) {
        return;
    }
    s_imu_probing = true;

    if (!imu_try(QMI_ADDR_LO) && !imu_try(QMI_ADDR_HI)) {
        ESP_LOGW(TAG, "no QMI8658 answered; motion sensing unavailable");
        s_imu_probed = true;
        s_imu_probing = false;
        return;
    }

    /* A SOFT RESET FIRST.
     *
     * Without it the part can come up in whatever state the previous firmware
     * left it, and the configuration below then lands on top of that rather
     * than replacing it. That is what happened here: WHO_AM_I answered, the
     * writes appeared to succeed, and every axis read railed at full scale.
     * The datasheet's init sequence starts with a reset for exactly this
     * reason. */
    imu_wr(QMI_REG_RESET, 0xB0);
    vTaskDelay(pdMS_TO_TICKS(50));

    /* CTRL1: address auto-increment for block reads, little-endian.
     * CTRL2: bits [6:4] are full scale (001 = +/-4 g), bits [3:0] the output
     *        rate (0110 = 125 Hz). This was 0x24 - which is 010, +/-8 g - so
     *        every reading came back at half its true value and a device flat
     *        on a desk measured 473 mg of gravity instead of 1000. Nothing
     *        crashed; the swing thresholds simply became twice as hard to
     *        reach, which would have quietly made walking hard to detect.
     * CTRL7: accelerometer on, GYROSCOPE OFF - nothing here needs angular
     *        rate, and leaving it running would cost current on a device that
     *        may be in somebody's pocket for hours. */
    imu_wr(QMI_REG_CTRL1, 0x40);
    imu_wr(QMI_REG_CTRL2, 0x16);
    imu_wr(QMI_REG_CTRL7, 0x01);
    vTaskDelay(pdMS_TO_TICKS(50));

    /* READ THE CONFIGURATION BACK.
     *
     * A write that silently did not land is indistinguishable from one that
     * did, right up until the data is nonsense - which is how a railed
     * accelerometer got as far as the motion engine. Reading the control
     * registers back turns "I asked for this" into "it is set to this". */
    {
        uint8_t c1 = 0, c2 = 0, c7 = 0, st0 = 0;
        imu_rd(QMI_REG_CTRL1, &c1, 1);
        imu_rd(QMI_REG_CTRL2, &c2, 1);
        imu_rd(QMI_REG_CTRL7, &c7, 1);
        imu_rd(QMI_REG_STATUS0, &st0, 1);
        ESP_LOGI(TAG, "QMI8658 ctrl1=0x%02X ctrl2=0x%02X ctrl7=0x%02X st0=0x%02X",
                 c1, c2, c7, st0);
        if (c2 != 0x16 || !(c7 & 0x01)) {
            ESP_LOGW(TAG, "QMI8658 did not take its configuration");
        }
    }

    /* Prove it is actually producing data before claiming it works: a chip
     * that answers WHO_AM_I but was never configured would stream zeroes,
     * and zeroes read as "perfectly still" forever. */
    int32_t x = 0, y = 0, z = 0;
    s_imu_present = true;
    if (!pharos_bsp_imu_read(&x, &y, &z)) {
        s_imu_present = false;
        s_imu_probed = true;
        s_imu_probing = false;
        ESP_LOGW(TAG, "QMI8658 did not return a sample; motion unavailable");
        return;
    }
    /* GRAVITY HAS TO READ AS GRAVITY.
     *
     * Whatever way up the board is, the magnitude at rest is one g. Checking
     * only that it is "not near zero" let a wrong full-scale setting through:
     * the part answered, the numbers looked plausible, and every reading was
     * half its true value - so the swing thresholds became twice as hard to
     * reach and walking would have gone undetected for a reason nothing on the
     * device could report.
     *
     * A band around one g catches a mis-scaled range, a part left asleep, and
     * a chip that is not a QMI8658 at all. It is also a real self-test: if
     * this passes, the units downstream are the units the engine expects. */
    const int32_t mag2 = x * x + y * y + z * z;
    if (mag2 < 700L * 700L || mag2 > 1400L * 1400L) {
        s_imu_present = false;
        ESP_LOGW(TAG,
                 "QMI8658 reads %ld,%ld,%ld mg - |a|=%ld, expected ~1000 at "
                 "rest; scale or range is wrong, motion disabled",
                 (long)x, (long)y, (long)z, (long)isqrt_i32(mag2));
        return;
    }
    ESP_LOGI(TAG, "motion sensing live (%ld,%ld,%ld mg at rest)", (long)x,
             (long)y, (long)z);
}

bool pharos_bsp_imu_present(void)
{
    imu_probe();
    return s_imu_present;
}

bool pharos_bsp_imu_read(int32_t *x_mg, int32_t *y_mg, int32_t *z_mg)
{
    if (!s_imu) {
        return false;
    }
    uint8_t raw[6];
    if (!imu_rd(QMI_REG_AX_L, raw, sizeof(raw))) {
        return false;
    }
    /* Little-endian signed 16-bit per axis. At +/-4 g full scale the LSB is
     * 4000 mg / 32768 - done as a multiply and shift so the hot path stays
     * integer. */
    for (unsigned i = 0; i < 3; i++) {
        const int16_t v = (int16_t)((uint16_t)raw[i * 2] |
                                    ((uint16_t)raw[i * 2 + 1] << 8));
        const int32_t mg = ((int32_t)v * 4000) / 32768;
        if (i == 0 && x_mg) *x_mg = mg;
        if (i == 1 && y_mg) *y_mg = mg;
        if (i == 2 && z_mg) *z_mg = mg;
    }
    return true;
}

static void axp_probe(void)
{
    if (s_axp_probed) {
        return;
    }
    s_axp_probed = true;

    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus) {
        ESP_LOGW(TAG, "no I2C bus handle; battery telemetry unavailable");
        return;
    }
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 100000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_axp) != ESP_OK) {
        ESP_LOGW(TAG, "could not attach to the PMU at 0x%02X", AXP_ADDR);
        return;
    }
    uint8_t id = 0;
    if (!axp_rd(AXP_REG_ID, &id, 1)) {
        ESP_LOGW(TAG, "PMU at 0x%02X did not answer; battery unavailable", AXP_ADDR);
        return;
    }
    if (id != AXP_CHIP_ID) {
        /* Something is there, but it is not the part this code understands.
         * Reporting its registers as a battery percentage would be inventing
         * a number, so it does not. */
        ESP_LOGW(TAG, "0x%02X answered with chip id 0x%02X, expected 0x%02X - "
                      "not reading it as a battery", AXP_ADDR, id, AXP_CHIP_ID);
        return;
    }
    /* Turn the battery-voltage ADC channel on; without it VBAT reads zero and
     * a zero would look like a flat pack rather than a disabled converter. */
    uint8_t adcen = 0;
    if (axp_rd(AXP_REG_ADCEN, &adcen, 1)) {
        axp_wr(AXP_REG_ADCEN, (uint8_t)(adcen | 0x01));
    }
    s_axp_present = true;
    ESP_LOGI(TAG, "AXP2101 found at 0x%02X; battery telemetry live", AXP_ADDR);
}

bool pharos_bsp_battery(pwr_battery_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->capacity_mah = PHAROS_BOARD_BATTERY_MAH;

    axp_probe();
    if (!s_axp_present) {
        out->present = false;
        return false;
    }

    uint8_t st1 = 0, st2 = 0, soc = 0, vb[2] = { 0, 0 };
    if (!axp_rd(AXP_REG_ST1, &st1, 1) || !axp_rd(AXP_REG_ST2, &st2, 1)) {
        return false;
    }
    out->present = (st1 & 0x08) != 0;
    /* REG00 bit 5: VBUS good - USB power is connected and usable. */
    out->external = (st1 & 0x20) != 0;
    /* bits[6:5]: 0 standby, 1 charging, 2 discharging */
    out->charging = (((st2 >> 5) & 0x03) == 0x01);

    if (axp_rd(AXP_REG_VBATH, vb, 2)) {
        /* 14 bits across two registers, already in millivolts. */
        out->mv = (uint16_t)((((uint16_t)vb[0] & 0x3F) << 8) | vb[1]);
    }
    if (axp_rd(AXP_REG_SOC, &soc, 1) && soc <= 100u) {
        out->soc_pct = soc;
        /* The gauge answered, which is not the same as the gauge being right.
         * See pwr_soc_is_approx(): the counter restarts at zero after a reset
         * and climbs back, and a pack that was charging at 43 percent does not
         * reappear at 0. The reading stands - we have nothing better - but it
         * is marked, so nothing downstream raises an alarm on it. */
        out->soc_approx = pwr_soc_is_approx(out->soc_pct, out->mv);
    } else if (out->mv) {
        /* No fuel gauge answer: fall back to the pack curve, and be clear in
         * the only way code can be - a linear 3.3-4.2 V map is a rough guide,
         * not a gauge. Callers see a percentage either way; the difference is
         * that this one cannot be better than approximate. */
        const int mv = (int)out->mv;
        int pct = (mv - 3300) * 100 / (4200 - 3300);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        out->soc_pct = (uint8_t)pct;
        out->soc_approx = true; /* the curve is a guide, never a gauge */
    }
    return out->present;
}

static int s_rotation;

int pharos_bsp_rotation(void) { return s_rotation; }

bool pharos_bsp_rotate(int degrees)
{
    bsp_display_rotation_t r;
    switch (degrees) {
    case 0:   r = BSP_DISPLAY_ROTATE_0;   break;
    case 90:  r = BSP_DISPLAY_ROTATE_90;  break;
    case 180: r = BSP_DISPLAY_ROTATE_180; break;
    case 270: r = BSP_DISPLAY_ROTATE_270; break;
    default:  return false;
    }
    /* UNDER THE DISPLAY LOCK, BECAUSE THIS IS THE PANEL'S OWN IO.
     *
     * The only caller is the `rotate` console command, which runs on the REPL
     * task - while the LVGL task may be in the middle of flushing a frame out
     * of the same bus. Re-orienting the panel from underneath an in-flight
     * transfer is the same class of fault as the console re-initialising the
     * Wi-Fi driver on its own task, and it is fixed the same way: take the
     * lock the display task takes.
     *
     * The lock is held for the rotation ONLY. The NVS write below is slow and
     * does not touch the panel, so it stays outside - holding a display lock
     * across flash is how a frame gets dropped. */
    if (!pharos_bsp_display_lock(1000)) {
        ESP_LOGW(TAG, "rotate: display busy, not touching the panel");
        return false;
    }
    const esp_err_t rot_err = bsp_display_rotation_set(r);
    pharos_bsp_display_unlock();
    if (rot_err != ESP_OK) {
        return false;
    }
    s_rotation = degrees;

    /* Remember it: which way is up is a property of how this particular
     * operator holds the thing, not of the build. */
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "rot", degrees);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "panel rotation set to %d degrees", degrees);
    return true;
}

static void rotation_restore(void)
{
    nvs_handle_t h;
    int32_t deg = -1;
    if (nvs_open("pharos", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_i32(h, "rot", &deg) != ESP_OK) {
            deg = -1;
        }
        nvs_close(h);
    }
    if (deg == 0 || deg == 90 || deg == 180 || deg == 270) {
        pharos_bsp_rotate((int)deg);
    }
}

void pharos_bsp_brightness(uint8_t level)
{
    /* The operator's dimmer and the screen saver's. Remembered, because a
     * page change dips to black and has to know where to come back to; and
     * held until the dip is over if one is under way. */
    s_level = level;
    if (s_dip != DIP_NONE) {
        return;
    }
    /* ONE BUS, AND IT HAS NO LOCK OF ITS OWN.
     *
     * The brightness is a command to the panel, down the same bus as the
     * pixels, and this is called from the interface's task while LVGL's may
     * be half way through sending a frame. The panel driver keeps count of
     * what it has queued and is not written to be entered twice: sent from
     * here in the middle of a frame, the command took the driver's attention
     * from a strip of pixels and that strip never arrived. On the glass that
     * was torn lines across whatever was being redrawn at the time - which,
     * when the brightness tile is tapped, is the brightness tile, lighting
     * under the finger and changing its fill (reported by the owner,
     * 2026-12-04). At worst each task collects a finished transfer the
     * other is waiting for, and the driver waits for ever for one that will
     * not come: LVGL's task stops inside a frame with the display held, and
     * the screen is frozen until a reset (seen on the bench the same day,
     * every paint refused for minutes). Everything else that moves the
     * brightness already does it from LVGL's own task, for this reason.
     *
     * So the display is taken first: while it is held no frame is being
     * drawn, and the driver finishes anything still on the wire before it
     * sends a command. If the display cannot be had in a quarter of a
     * second, the level is left for the next frame to apply
     * (display_refr_start_cb) rather than sent across one. */
    if (pharos_bsp_display_lock(250)) {
        if (s_dip == DIP_NONE) {
            s_level_owed = false;
            s_panel_pct = -1;
            panel_level(level);
        }
        pharos_bsp_display_unlock();
    } else {
        s_level_owed = true;
    }
}

bool pharos_bsp_orientation(int16_t *pitch_cdeg, int16_t *roll_cdeg)
{
    /* NOT IMPLEMENTED, and nothing calls it. The IMU driver reads
     * acceleration for stillness and steps (pharos_sense); it derives no
     * pitch or roll. Returning false is the honest answer until it does. */
    if (pitch_cdeg) *pitch_cdeg = 0;
    if (roll_cdeg) *roll_cdeg = 0;
    return false;
}

#endif /* build path */

/* ---- diagnosis, for the console ------------------------------------- */

const char *pharos_disp_result_name(pharos_disp_result_t r)
{
    switch (r) {
    case PHAROS_DISP_UNTRIED:  return "not attempted (vendor BSP off)";
    case PHAROS_DISP_OK:       return "up";
    case PHAROS_DISP_REPAIRED: return "up (repaired; touch failed)";
    case PHAROS_DISP_FAILED:   return "FAILED";
    default:                   return "?";
    }
}

/* ---- the screen, as the operator actually sees it ---------------------
 *
 * Until this existed, the only way to know what the face looked like was
 * tools/render, which re-implements the geometry on a laptop. A model that
 * quietly disagrees with the firmware will talk you into the wrong fix, and it
 * did: the ring layout validated label positions a quarter-turn from where
 * they were drawn, and three separate attempts to fix the guard failed because
 * the render agreed with the guard rather than with the panel.
 *
 * This renders the LIVE widget tree - the real objects, the real theme, the
 * real truncation - into a buffer we supply, and streams it out.
 *
 * WHY RUN-LENGTH ENCODED, AND WHY THAT IS NOT A SHORTCUT. The panel is 466x466
 * at 16 bits, which is 434 KB raw; base64 makes it 580 KB, and the console
 * would be busy for a long time. But this is a round face on an AMOLED whose
 * background is true black, so most rows are one colour from end to end and
 * the whole frame is a few per cent of that. The compression is high precisely
 * BECAUSE of a design decision made for other reasons.
 *
 * The buffer is PSRAM. Internal DMA RAM is the scarce thing on this board -
 * the draw buffers and the Wi-Fi driver compete for it - and a debug feature
 * that could starve the display would be a poor trade.
 */
#if defined(CONFIG_PHAROS_HAS_VENDOR_BSP) && defined(CONFIG_LV_USE_SNAPSHOT)

#include "draw/snapshot/lv_snapshot.h"

#define FB_W BSP_LCD_H_RES
#define FB_H BSP_LCD_V_RES

/* Every payload line carries this marker.
 *
 * THE DUMP SHARES THE CONSOLE WITH THE LOGGER, AND THE LOGGER DOES NOT WAIT.
 * The first version emitted bare base64 lines, so any ESP_LOG that landed
 * mid-transfer was spliced into the payload by the host decoder and every
 * pixel after it was invented. That is the worst failure a debug tool can
 * have: it sent us hunting a rendering fault that was never on the glass.
 * A marker the logger cannot forge makes a stray line skippable instead of
 * fatal, and the checksum below catches anything the marker misses. */
#define FB_MARK "FB:"

/* STREAMING BASE64, WITH THE 76-COLUMN LINE DISCIPLINE THE HOST EXPECTS.
 *
 * The first version encoded one whole-screen buffer in a single call. The
 * dump now hands over the RLE bytes a row at a time (see the note on the two
 * passes in pharos_bsp_screen_dump), and base64 works in groups of three
 * bytes, so the encoder keeps up to two bytes of carry between calls: a row
 * boundary must never force '=' padding into the middle of the stream, which
 * the host would read as the end of it. */
typedef struct {
    uint8_t carry[3];
    unsigned nc;
    char line[80];
    unsigned col;
} fb_b64_t;

static void fb_b64_group(fb_b64_t *s, const uint8_t *p, unsigned n)
{
    static const char *T =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const uint32_t a = p[0];
    const uint32_t b = (n > 1u) ? p[1] : 0;
    const uint32_t c = (n > 2u) ? p[2] : 0;
    const uint32_t v = (a << 16) | (b << 8) | c;
    s->line[s->col++] = T[(v >> 18) & 63];
    s->line[s->col++] = T[(v >> 12) & 63];
    s->line[s->col++] = (n > 1u) ? T[(v >> 6) & 63] : '=';
    s->line[s->col++] = (n > 2u) ? T[v & 63] : '=';
    if (s->col >= 76u) {
        s->line[s->col] = '\0';
        printf(FB_MARK "%s\n", s->line);
        s->col = 0;
    }
}

static void fb_b64_put(fb_b64_t *s, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        s->carry[s->nc++] = p[i];
        if (s->nc == 3u) {
            fb_b64_group(s, s->carry, 3u);
            s->nc = 0;
        }
    }
}

static void fb_b64_finish(fb_b64_t *s)
{
    if (s->nc) {
        fb_b64_group(s, s->carry, s->nc);
        s->nc = 0;
    }
    if (s->col) {
        s->line[s->col] = '\0';
        printf(FB_MARK "%s\n", s->line);
        s->col = 0;
    }
}

/* FNV-1a over the encoded bytes. Not a security hash - it is here so the
 * host can tell a clean frame from a mangled one rather than painting
 * whatever arrived. */
#define FB_FNV_SEED 2166136261u
static uint32_t fb_fnv1a(uint32_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/* ONE PASS OVER THE SNAPSHOT, A ROW AT A TIME. The RLE bytes of each row go
 * to `sink` as they are made (count LE16, pixel LE16; a run never crosses a
 * row, so the decoder can resynchronise on a row boundary if a byte is lost
 * on the wire). Returns the byte count. */
typedef void (*fb_sink_t)(void *ctx, const uint8_t *p, size_t n);

static size_t fb_rle_rows(const lv_draw_buf_t *buf, uint8_t *row_rle,
                          fb_sink_t sink, void *ctx)
{
    size_t total = 0;
    for (uint32_t y = 0; y < FB_H; y++) {
        const uint16_t *row =
            (const uint16_t *)((const uint8_t *)buf->data + (size_t)y * buf->header.stride);
        size_t k = 0;
        uint32_t x = 0;
        while (x < FB_W) {
            const uint16_t px = row[x];
            uint32_t run = 1;
            while (x + run < FB_W && row[x + run] == px && run < 0xFFFFu) {
                run++;
            }
            row_rle[k++] = (uint8_t)(run & 0xFF);
            row_rle[k++] = (uint8_t)(run >> 8);
            row_rle[k++] = (uint8_t)(px & 0xFF);
            row_rle[k++] = (uint8_t)(px >> 8);
            x += run;
        }
        sink(ctx, row_rle, k);
        total += k;
    }
    return total;
}

static void fb_sink_hash(void *ctx, const uint8_t *p, size_t n)
{
    uint32_t *h = ctx;
    *h = fb_fnv1a(*h, p, n);
}

static void fb_sink_b64(void *ctx, const uint8_t *p, size_t n)
{
    fb_b64_put((fb_b64_t *)ctx, p, n);
}

bool pharos_bsp_screen_dump(void)
{
    if (!pharos_bsp_display_lock(1000)) {
        printf("dump: display busy\n");
        return false;
    }

    /* Ours, in PSRAM, freed before we return. Holding half a megabyte for a
     * debug feature that is used occasionally would be the wrong trade. */
    lv_draw_buf_t *buf = lv_draw_buf_create(FB_W, FB_H, LV_COLOR_FORMAT_RGB565,
                                            LV_STRIDE_AUTO);
    if (!buf) {
        printf("dump: no buffer\n");
        pharos_bsp_display_unlock();
        return false;
    }
    /* CLEARED FIRST, SO UNRENDERED PIXELS READ AS BLACK RATHER THAN AS
     * WHATEVER WAS IN PSRAM.
     *
     * The first capture came back with a magenta band across the bottom
     * rows - not on the panel, only in the dump. A debug tool that invents
     * pixels is worse than no debug tool, because it sends you hunting a
     * rendering fault that does not exist. If the band survives this it is
     * real; if it goes black, the snapshot simply did not cover those rows
     * and the dump must say so rather than paint them. */
    lv_draw_buf_clear(buf, NULL);
    const bool taken = lv_snapshot_take_to_draw_buf(lv_screen_active(),
                                                    LV_COLOR_FORMAT_RGB565,
                                                    buf) == LV_RESULT_OK;

    /* THE LOCK GOES BACK THE MOMENT THE PIXELS ARE OURS. Encoding and
     * emitting take seconds; the first version held the LVGL lock for all of
     * it, so the UI task's own lock attempt timed out and logged a failure -
     * which then landed in the middle of this payload. The capture is a
     * snapshot, already copied, and owes the display nothing from here on. */
    pharos_bsp_display_unlock();
    if (!taken) {
        printf("dump: snapshot failed\n");
        lv_draw_buf_destroy(buf);
        return false;
    }

    /* TWO PASSES, NO SECOND BUFFER.
     *
     * The dump used to RLE the whole screen into a second PSRAM buffer sized
     * at half the worst case - 425 KB - so the header could promise the
     * length and the checksum before a byte went out. The app image is
     * copied into PSRAM at boot (CONFIG_SPIRAM_XIP_FROM_PSRAM), so every
     * image added to the firmware is also PSRAM gone at runtime, and the day
     * the modelled props arrived that second buffer stopped fitting next to
     * the snapshot: "dump: no rle buffer", no screen could be captured. The
     * encoding is deterministic, so a first pass that only counts and hashes
     * costs ten milliseconds and makes the same promise with a row's worth
     * of memory. */
    uint8_t *row_rle = heap_caps_malloc((size_t)FB_W * 4u, MALLOC_CAP_SPIRAM);
    if (!row_rle) {
        printf("dump: no row buffer\n");
        lv_draw_buf_destroy(buf);
        return false;
    }
    uint32_t hash = FB_FNV_SEED;
    const size_t n = fb_rle_rows(buf, row_rle, fb_sink_hash, &hash);
    printf("PHAROSFB2 %u %u rgb565rle %u %08x\n", (unsigned)FB_W, (unsigned)FB_H,
           (unsigned)n, (unsigned)hash);
    fb_b64_t b64 = { .nc = 0, .col = 0 };
    const size_t sent = fb_rle_rows(buf, row_rle, fb_sink_b64, &b64);
    fb_b64_finish(&b64);
    printf("PHAROSFB END\n");

    /* Only a free: lv_draw_buf_destroy touches nothing of LVGL's but this
     * buffer, so it needs no lock. */
    heap_caps_free(row_rle);
    lv_draw_buf_destroy(buf);
    if (sent != n) {
        /* Cannot happen - the pixels did not change between passes - but a
         * tool that promises a length owes a word when it misses it. */
        printf("dump: pass mismatch %u != %u\n", (unsigned)sent, (unsigned)n);
        return false;
    }
    return true;
}

#else
bool pharos_bsp_screen_dump(void)
{
    printf("dump: not built with a panel\n");
    return false;
}
#endif
