/* Pharos HUD - hud_state.inc
 *
 * THE WIDGETS AND WHAT IS REMEMBERED ABOUT THEM: every page's objects, the
 * shared chrome, and the last value drawn wherever a repaint compares
 * against one. Read this first.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

static const char *TAG = "hud";

/* ---- chrome, from the theme ------------------------------------------ */

#define C_RIM    (pharos_theme()->rim)
#define C_TRACK  (pharos_theme()->track)
#define C_TRACK2 (pharos_theme()->track2)
#define C_TEXT   (pharos_theme()->text)
#define C_DIM    (pharos_theme()->dim)
#define C_DIMMER (pharos_theme()->dimmer)
#define C_GHOST  (pharos_theme()->ghost)
#define C_ACCENT (pharos_theme()->accent)

/* ---- the widget tree -------------------------------------------------- */

typedef enum {
    PAGE_SPLASH = 0,
    PAGE_HOME,
    PAGE_BROWSE,
    PAGE_GUIDE,
    PAGE_BARS,
    PAGE_CARD,   /* one thing, explained: the alert and the found-item page */
    PAGE_STORY,  /* WHAT I FOUND: every sighting as a card                  */
    PAGE_N,
} hud_page_t;

static lv_obj_t *s_page[PAGE_N];
static hud_page_t s_current = PAGE_SPLASH;
static bool s_built;

/* Shared chrome */
static lv_obj_t *s_tell;
/* THE CHARGE ARC, AND WHY THE READING IS NOT BESIDE IT.
 *
 * The arc lives outside the score ring so the two can never be confused for
 * one instrument. That leaves a band ELEVEN PIXELS deep between the score
 * ring's outer edge and the glass, which is the whole reason the percentage
 * used to look wrong there: the smallest face on this device is fourteen
 * pixels tall, so any reading written in that band overlapped the score ring
 * below it and its own arc above it. It was not badly positioned, it was
 * unpositionable.
 *
 * So the arc carries the level on the rim - that is what an arc is for - and
 * the number sits in the clear band INSIDE the ring, where there is room for
 * it to be read. */
#define BATT_R   446 /* outer, clear of the score ring at 412          */
#define BATT_W_  3   /* thin, so the reading fits inside it on the rim  */
static lv_obj_t *s_batt_track, *s_batt_fill, *s_batt_txt;
/* What the charge reading WANTS to do, decided by the battery mode, kept so a
 * page change can overrule it. See batt_place(). */
static bool s_batt_want;
static int s_batt_last = -2;
static pharos_batt_mode_t s_batt_mode = PHAROS_BATT_AUTO;   /* the permanent receive-only pip */
static lv_obj_t *s_toast;

/* The aura: one picture of a glow, in flash, whose COLOUR is the verdict.
 * See aura_build() for the seven discs it used to be and what they cost. */
extern const lv_image_dsc_t pharos_aura_img; /* img/pharos_aura_img.c */
/* The home rim's four arcs, and where each goes: img/pharos_rim_img.c. */
extern const lv_image_dsc_t pharos_rim_img[PH_GROUP_N];
extern const int16_t pharos_rim_at[PH_GROUP_N][2];
static lv_obj_t *s_aura;
static uint32_t s_aura_rgb = 0xFFFFFFFFu;

/* The card's one button: its touch target (the pill itself is s_c_act). */
static lv_obj_t *s_zone_act;

/* ---- the glyph beside the keeper ----
 *
 * Up to PH_GLYPH_MAX strokes, each its OWN lv_line. One line carrying ten
 * segments would get a bounding box spanning the whole mark and, worse, the
 * whole screen if any coordinate were absolute - which is lesson 4 in this
 * file and cost 7% of the device's frames once already. Each stroke is
 * anchored at its own box with points relative to it.
 *
 * lv_line_set_points() keeps the ARRAY BY POINTER in LVGL 9. A points array
 * on the stack is read after the function returns, so these are static and
 * live as long as the widget does. */
/* The card's picture of what was found, drawn at the keeper's side. */
static lv_obj_t *s_c_glyph[PH_GLYPH_MAX];
static lv_point_precise_t s_c_glyph_pts[PH_GLYPH_MAX][2];

/* HOME */
static lv_obj_t *s_h_name[PH_GROUP_N];
/* THE RIM: an arc for each question and a tick for each armed check.
 *
 * An arc is a stored picture (pharos_rim_img), not an lv_arc: a tick lies
 * on it, so the piece under every tick that changes is drawn again, and a
 * picture has nothing to set up. See home_build() and tools/rim/gen_rim.py.
 *
 * A tick is a short straight line across the arc. A line is masked over its
 * own few pixels and nothing else, so twenty of them cost less than one of
 * the dots' rounded fills did. s_h_tick_was is what each is currently drawn
 * as: every write is compared against it first, because a line told its
 * points again repaints whether or not they moved. */
static lv_obj_t *s_h_arc[PH_GROUP_N];
static lv_obj_t *s_h_tick[PH_TICK_MAX];
static lv_point_precise_t s_h_tick_pt[PH_TICK_MAX][2];
typedef struct { int16_t x0, y0, x1, y1; uint8_t w; bool set; } home_bar_t;
static home_bar_t s_h_tick_was[PH_TICK_MAX];
static float s_h_tick_at[PH_TICK_MAX];     /* each drawn tick's bearing */
static uint8_t s_h_tick_kind[PH_TICK_MAX]; /* ...and what it says, a ph_tick_t */
static unsigned s_h_ticks;
/* The ping: one more line, under the tick that holds the radio. */
static lv_obj_t *s_h_ping;
static lv_point_precise_t s_h_ping_pt[2];
static home_bar_t s_h_ping_was;
/* The keeper, and the mood it is currently showing (PH_MOOD_N = none yet).
 * Compared before every set_src: an image source change invalidates the
 * whole sprite, and at 20 Hz that is lesson 3 of this file all over again. */
static lv_obj_t *s_h_keeper;
static lv_obj_t *s_h_clock, *s_h_word, *s_h_sub, *s_h_active, *s_h_ring, *s_h_track;
static unsigned s_h_n;

/* THE LAMP. Six annular bands of falling tint, swept to the watch holding
 * the radio. An lv_arc with a large width IS an annular sector, so the beam
 * costs six arcs and no custom drawing - and because each is its own widget
 * with its own bounding box, moving the beam invalidates the beam. */
/* TEN BANDS, NOT SIX, AND MUCH FAINTER.
 *
 * Six bands running 150 down to 40 drew a solid brown trapezoid - the steps
 * between them were visible as hard edges and the whole thing read as a
 * rectangle somebody had left on the screen, not as light. Light has no
 * edges. Ten bands falling from 64 to nearly nothing is below the point the
 * eye resolves a band, and faint enough that it suggests the lamp rather
 * than competing with the headline it passes. */
/* THREE BANDS, AND THE REASON IS MEMORY, NOT TASTE.
 *
 * Ten bands made the prettiest beam and an lv_arc is an expensive object:
 * three style parts, each with its own property array. Ten of them, plus the
 * six-cell tally, took internal DMA-capable RAM from 40 KB to 14 KB - and at
 * 14 KB the Wi-Fi driver cannot initialise at all. The device sat there
 * drawing a beautiful picture of a room it had stopped listening to, which
 * is the worst failure this product can have, because it looks like success.
 *
 * Three bands with a steeper falloff read almost identically at arm's length
 * and cost a third of the memory. The screen is not allowed to outbid the
 * radio: nothing on this glass is worth more than the thing it is reporting
 * on. */
/* FOUR, AND THEY ARE NESTED BY ANGLE RATHER THAN BY RADIUS.
 *
 * The beam was three annular bands stacked outward, each dimmer than the
 * last, and it read as a flat brown wedge rather than as light. The reason
 * is that it was softening along the wrong axis: light does not band with
 * distance, and three steps of opacity across 80 px put two visible seams
 * straight across the middle of the beam.
 *
 * What the eye reads as light is a soft EDGE. So all four spans now run the
 * full length and differ only in how wide an angle they cover - 34, 24, 15
 * and 8 degrees - each brighter than the one outside it. The result is a
 * bright core fading sideways into nothing, with no seam anywhere along it,
 * for one more object than before. */
#define HOME_BEAM_BANDS 4

/* Angular half-widths and opacities, outermost first. Kept as a table
 * because they were tuned against a photograph of the glass and the next
 * person to change them should be able to see what they are changing. */
/* EVEN, ALL FOUR. Each span is drawn from (bearing - width/2) in whole
 * degrees, and half of 25 or of 13 is not a whole degree: the two brightest
 * spans sat half a degree - a pixel and a half at this radius - to one side
 * of the dot they were lighting. */
static const uint8_t k_beam_deg[HOME_BEAM_BANDS] = { 52, 38, 26, 14 };
/* THE OUTER TWO ARE NEARLY INVISIBLE ON PURPOSE.
 *
 * At 16 and 34 over true black they still read as two distinct brown
 * blocks - an AMOLED's black is so black that even a faint fill has a hard
 * visible edge, which is the opposite of the usual assumption that low
 * opacity hides a boundary. The outermost spans exist only to take the step
 * out of the one inside them, so they are set below where that edge
 * resolves and the beam ends in a gradient rather than a line. */
static const uint8_t k_beam_opa[HOME_BEAM_BANDS] = { 7, 18, 45, 115 };

/* THE BEAM LIVES ON THE RIM, NOT ACROSS THE FACE.
 *
 * A searchlight drawn from the lamp out to r=186 sweeps over everything in
 * the lower half of the circle, and the lower half of this circle is where
 * the six counters are. Photographed, the beam was drawn straight through
 * CAMERAS and SKIMMERS. There is no opacity at which that is acceptable: a
 * decoration that makes the content behind it harder to read has inverted
 * its own priority.
 *
 * So it became the band the dots already live in - r=172 to 196, with the
 * dots at 178 sitting inside it, which is also what it MEANS: the lamp is
 * lighting that part of the rim, and the watch standing there is the one
 * holding the radio. The tally's worst corner is at 170, so it clears by
 * two pixels, and the dot arc deliberately skips the bottom notch, so the
 * beam can never point at the sentence or the clock either.
 *
 * An annulus from r0 to r1 is an arc of width r1-r0 on an object 2*r1
 * across. Getting that wrong is silent - the arc just lands somewhere else. */
/* CENTRED ON THE DOTS, which is the one thing the paragraph above says and
 * the numbers did not do: the band ran from 172 to 196, its middle at 184,
 * with the dots at PD_RING_DOT_R = 178 - six pixels inside the middle of
 * their own light, the listening dot hanging out of the inner edge. Reported
 * from the glass on 2026-12-03, the day the beam first moved and somebody
 * looked at where it landed. Fifteen either side of the dots' own radius
 * holds the listening dot (22 px, 25 at the top of its pop) with room over. */
#define HOME_BEAM_HALF 15
#define HOME_BEAM_R0 (PD_RING_DOT_R - HOME_BEAM_HALF)
#define HOME_BEAM_R1 (PD_RING_DOT_R + HOME_BEAM_HALF)
static lv_obj_t *s_h_beam[HOME_BEAM_BANDS];
/* THE BEAM LIVES IN A BOX THAT FOLLOWS IT.
 *
 * An arc is drawn by masking every row of the circle it is part of: the
 * four spans of the beam light a few degrees of the rim and were each paid
 * for as a ring 386 px across - 111 ms of the home page's 327, measured on
 * the board with the beam hidden and shown. A child is clipped to its
 * parent, so each span is the child of a box kept just big enough to hold
 * it (pr_sector_box), and stays where it always was by being placed at
 * minus the box's own position. The rounded ends reach half the band's
 * width past the span, which is what the pad is for.
 *
 * A BOX EACH, NOT ONE BETWEEN THEM. One box round the widest span took the
 * beam to 29 ms, and three of the four spans were still being masked across
 * a box they fill a quarter of: the brightest is 14 degrees wide and was
 * paid for as 52. With its own box each, 20 ms - about 5 a span whatever
 * its size, which is what an arc costs to set up, strip after strip. */
#define HOME_BEAM_PAD (HOME_BEAM_HALF + 2)
static lv_obj_t *s_h_beam_box[HOME_BEAM_BANDS];
static pr_rect_t s_h_beam_rect[HOME_BEAM_BANDS];
static int s_h_beam_at = -1;
static unsigned s_h_beam_n; /* the ring size the beam was aimed for */
/* THE HAND-OVER, AS A MOVEMENT.
 *
 * s_h_beam_from is the watch the beam is leaving; while a sweep runs the
 * beam is somewhere between that and s_h_beam_at. s_h_beam_tick is when the
 * last sweep began, for the keeper's glance. s_h_grown is how far the tick
 * of the check holding the radio has grown into its long shape (0 at rest,
 * 255 grown: ph_tick_bar), because it grows as the beam lands. */
static float s_h_beam_deg_from; /* the bearing the beam is leaving      */
static float s_h_beam_deg_to;   /* ...and the one it is aimed at        */
static uint32_t s_h_beam_tick;
/* Effects switched off from the console (`screen fx`), one bit each, so what
 * each costs can be measured on the board instead of argued about. Zero in
 * normal use. */
static volatile uint32_t s_fx_off;
/* Which way the next page change went (pharos_hud_travel), and which way
 * the headings now settling came from. */
static volatile int8_t s_travel;
static int8_t s_glide_dir;
static bool s_h_beam_swept;
static uint8_t s_h_grown = 255;

/* The tally: three plain counts, and the sentence above them. */
/* ONE LABEL PER CELL, NOT TWO.
 *
 * The count and its caption were separate widgets, which is twelve objects
 * for six numbers on a device that had just run out of the memory its radio
 * needs. They are one two-line label now ("0\nCAMERAS"), which halves it.
 *
 * Safe because the height is CONSTANT: it is always exactly two lines, so
 * the label never re-lays-out and the invalidated region never moves - which
 * is the trap that makes wrapping labels forbidden elsewhere in this file.
 * The two lines are set in one font; the number reads large because it is
 * short and alone on its line, not because it is styled. */
static lv_obj_t *s_h_tally_n[6];
static lv_obj_t *s_h_plain;
/* One quiet line of counts, replacing the six-cell tally: six zeros on the
 * front page were the most-read thing on it and said the least. */
static lv_obj_t *s_h_count;

/* THE CARD: one finding, said properly. The keeper, what kind of thing it
 * is, its name, when, and what to do - the page the alert opens on and the
 * page a row of WHAT I FOUND opens. */
#define CARD_LINES 4
#define CARD_CAP   26
#define CARD_STEP  24
#define CARD_PAGES 3      /* twelve lines hold the longest advice written */
#define CARD_PAGE_MS 7000u
static lv_obj_t *s_c_keeper, *s_c_kicker, *s_c_title, *s_c_when, *s_c_pill;
static lv_obj_t *s_c_prop;          /* the modelled thing, at the keeper's side */
static uint8_t s_c_prop_kind;       /* ph_prop_t currently shown             */
static lv_obj_t *s_c_line[CARD_LINES], *s_c_hint;
static lv_obj_t *s_c_act, *s_c_act_txt; /* the card's one button, when it has one */
static int16_t s_st_txt_w[PHAROS_HUD_ROWS], s_st_full_w[PHAROS_HUD_ROWS];
/* Where a row's text starts inside its card (the shared column: see
 * story_layout). */
static int16_t s_st_in[PHAROS_HUD_ROWS];

/* HOW A ROW WAS LAST ARRANGED, so that a repaint which says the same thing
 * writes nothing. A row is two lines (its kind over its name), one line set
 * in the middle of its card, or a label with its value at the right edge.
 * The layout puts every row back to two lines; the painter changes a row
 * only when it turns from one kind into another. */
enum { ST_ROW_TWO = 0, ST_ROW_SOLO, ST_ROW_PAIR };
static struct {
    int8_t mode;      /* ST_ROW_*                                         */
    int8_t label_ty;  /* a pair: the faces its two halves are set in...   */
    int8_t value_ty;
    int16_t label_w;  /* ...the room each was given...                    */
    int16_t value_w;
    int16_t column;   /* ...the column they were fitted to...             */
    int16_t edge;     /* ...and how far the value stops from the card's
                       * right edge                                       */
} s_st_row[PHAROS_HUD_ROWS];
/* What a pair says, kept here because LVGL cannot be asked. A label that is
 * shortened has its dots written into its own text, so what it answers is
 * not what it was given, and a comparison against that would set the label
 * again on every paint. In external memory: nothing reads these in a hurry. */
EXT_RAM_BSS_ATTR static char s_st_pair_label[PHAROS_HUD_ROWS][PH_ROW_LABEL_MAX];
EXT_RAM_BSS_ATTR static char s_st_pair_value[PHAROS_HUD_ROWS][16];
/* A value longer than its copy would never compare equal, and its row would
 * be set again on every paint. */
_Static_assert(sizeof(((struct pharos_lens_row *)0)->right) <= 16,
               "a lens' value no longer fits the copy the list keeps of it");
/* A row a press leaves where it is does not light under the finger. */
static bool s_st_still[PHAROS_HUD_ROWS];

/* WHAT I FOUND, as a page of its own rather than a borrowed table.
 *
 * It was the sensor detail page with "WHAT / LAST SEEN" column heads - an
 * engineer's spreadsheet of the one list a person actually reads. Each find
 * is a card now: tinted by how much it matters, its kind on top in its own
 * colour, its name, how long ago, and a chevron saying it opens. The cards
 * sit exactly on the row zones that page had, so the touch targets are the
 * ones the device already has. Empty, the keeper reads and says it is
 * listening - a blank black page reads as broken. */
static lv_obj_t *s_st_title, *s_st_sum, *s_st_foot, *s_st_hint;
static lv_obj_t *s_st_card[PHAROS_HUD_ROWS], *s_st_bar[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_kick[PHAROS_HUD_ROWS], *s_st_name[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_age[PHAROS_HUD_ROWS], *s_st_chev[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_val[PHAROS_HUD_ROWS]; /* a reading, large, at the right edge */
static lv_obj_t *s_st_keeper, *s_st_e1, *s_st_e2, *s_st_e3;

/* THE PAGER: where you are among the swipeable places. Five dots on the
 * bottom rim, and the live one IS the receive-only tell - it moves to the
 * dot for the page you are on, so the one permanent mark on the glass also
 * answers "where am I". */
#define PAGER_N   5
#define PAGER_DX  16
static lv_obj_t *s_pg[PAGER_N];
static int s_pg_at = -2;

/* BROWSE */
static lv_obj_t *s_b_kind, *s_b_kind_txt, *s_b_name, *s_b_l1, *s_b_l2;
static lv_obj_t *s_b_pos, *s_b_go, *s_b_go_txt, *s_b_rim;
/* The drawer card's picture: the keeper with the kit of the detector's
 * family. Drawn at 5/8 size - lv_image scales from flash at paint time, and
 * the browse card only repaints when the cursor moves. */
static lv_obj_t *s_b_pic;
static int s_b_dom = -1;

/* A DETECTOR'S OWN ROWS HAD A PAGE OF THEIR OWN HERE, AND IT IS GONE.
 *
 * It was a table - a small title, two column headings, one line a row - and
 * it was the one page on the device that still looked like the face before
 * this one. Its rows are drawn on the story page's cards now (the UI layer
 * turns each into a kicker, a name and a reading with ph_row_face), so there
 * is one list page to learn and twenty-five fewer objects to build. */

/* GUIDE */
static lv_obj_t *s_g_ghost;                 /* outline of the zone taught  */
static lv_obj_t *s_g_finger;                /* the pulsing fingertip       */
static lv_obj_t *s_g_title, *s_g_l1, *s_g_l2, *s_g_hint;
/* The keeper narrates the steps that have no demonstration of their own. */
static lv_obj_t *s_g_keeper;
static lv_obj_t *s_g_pip[10];               /* progress                    */
static lv_obj_t *s_g_swatch[4], *s_g_sw_txt[4];
static lv_obj_t *s_g_dot[8];                /* the mini home ring          */
static lv_obj_t *s_g_chip[4], *s_g_chip_txt[4];
static int s_g_step = -1;                   /* what is on screen now       */

/* SPLASH */
static lv_obj_t *s_s_name, *s_s_ver, *s_s_fence, *s_s_ring;
static lv_obj_t *s_s_keeper;
static unsigned s_s_step = 99;

/* BARS */
static lv_obj_t *s_bar_patch[6], *s_bar_name[6];

/* Touch zones */
static lv_obj_t *s_zone_main[4];
static lv_obj_t *s_zone_row[PHAROS_HUD_ROWS];
static lv_obj_t *s_zone_page[2];
static lv_obj_t *s_zone_start;
static lv_obj_t *s_zone_say; /* home: the two lines under the verdict */
static int s_zones_detail = -1;

static pharos_hud_nav_cb_t s_nav_cb;
static pharos_hud_row_cb_t s_row_cb;
static pharos_hud_home_cb_t s_home_cb;
static uint32_t s_toast_until_ms;
