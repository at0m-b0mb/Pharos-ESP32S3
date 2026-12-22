/* Pharos HUD - hud_lists.inc
 *
 * THE LIST PAGES: a row's place on the glass, a finding or a reading as a
 * card, and the quick settings, which are the same four cards as tiles.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* THE ROWS FOLLOW THE GLASS.
 *
 * A row can be as wide as the circle is at its own height, and the circle is
 * widest in the middle. Every row was once given its own chord, and the
 * stack sits eight pixels low, so four rows were four widths and it read as
 * a mistake. Then they were all given the narrowest row's width, which lined
 * them up and left the widest part of the panel empty.
 *
 * Now each row takes its chord and shares it with the row opposite, so the
 * list is a barrel: two widths, the same above the middle as below it. That
 * is the shape of the glass, and it reads as meant.
 *
 * The chord is taken at the centre of the card's rounded corner, not at its
 * square one: the corner is cut away exactly where the circle would have
 * clipped it, which is worth some twenty pixels of width. */
/* A ROW CARD: WHERE IT SITS AND HOW WIDE IT IS.
 *
 * Worked out in the design system (ph_list_dy, ph_list_w in pharos_halo.c),
 * where the host suite pins the numbers and checks that everything a lens
 * may put in a row fits the card. This file only draws what it is told. */
#define ROW_R       PH_LIST_R      /* corner radius of a row card */
#define ROW_W_MAX   PH_LIST_W_MAX  /* the middle rows stop short of the edge */
_Static_assert(PH_ROW_H == PS_CARD_H && PH_ROW_GAP == PS_CARD_GAP &&
               PH_ROWS == PHAROS_HUD_ROWS,
               "the design system and the HUD disagree about a row");

static int row_dy_n(unsigned i, unsigned n)
{
    return ph_list_dy(i, n);
}

static int row_w_n(unsigned i, unsigned n)
{
    return ph_list_w(i, n);
}

static int row_w(unsigned i)
{
    return ph_list_w(i, PHAROS_HUD_ROWS);
}

/* THE STORY PAGE HAS TWO SHAPES: A LIST AND A GRID.
 *
 * The quick settings are four tiles in a square (see pharos_hud_tiles). They
 * are the story page's own four cards and the row zones under them, laid out
 * again, rather than a second set of widgets: this device has about 15 KB of
 * internal memory to spare and a page of objects is not a small thing to ask
 * of it. Nothing here runs unless the shape changes, so a page that repaints
 * twenty times a second pays for one comparison. */
#define TILE_W    182
#define TILE_H    114
#define TILE_GAP  10
#define TILE_Y0   10    /* the grid's centre, under the title and its line */
#define STORY_KICK_OY (-13) /* a list row: its kind, above...  */
#define STORY_NAME_OY 9     /* ...its name                      */
/* The columns inside a card are the design system's (pharos_halo.h), which
 * checks on the host that a lens' longest row fits them. */
#define STORY_PAD     PH_LIST_PAD     /* from the card's edge to its text */
#define STORY_AGE_W   PH_LIST_ASIDE_W /* "2m ago", "start", "c11 -75"     */
#define STORY_CHEV_W  PH_LIST_CHEV_W
#define TILE_PAD  16
#define TILE_R    26
_Static_assert(PHAROS_HUD_ROWS == PHAROS_HUD_TILES, "the tiles are the rows");

#define TILE_LIT  56    /* of 255: the fill, over the tile's own colour */
/* The story page's shape: STORY_TILES, or how many rows its list is laid
 * out for. Four is the list as it was built. */
#define STORY_TILES (-1)
static int8_t s_st_shape = PHAROS_HUD_ROWS;

/* A SHORT LIST SITS IN THE MIDDLE OF THE GLASS.
 *
 * A list of one finding was drawn in the first of four slots, at the top,
 * with the lower half of the panel empty under it: the page looked as if
 * the rest had failed to load. A list that is all on one page is laid out
 * for the rows it has - one row across the middle, two either side of it,
 * three about it - and each row takes the width the circle has there. A
 * list that runs to a second page keeps its four slots, so a row does not
 * move when the page turns.
 *
 * The row zones move with the cards, and a zone with no row is hidden: left
 * where it was built it would lie over the rows that moved and answer for
 * them. */
/* A row that was a label and its value becomes an ordinary row again: its
 * name scrolls when it is long, as a name does, in the colour of a line
 * that is read, and the value's own label is put away. The caller sizes and
 * places the name. */
static void story_unpair(unsigned i)
{
    lv_obj_t *const name = s_st_name[i];
    show(s_st_val[i], false);
    if (name && lv_label_get_long_mode(name) != LV_LABEL_LONG_SCROLL_CIRCULAR) {
        lv_label_set_long_mode(name, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
    set_fg(name, C_TEXT);
    s_st_pair_label[i][0] = '\0';
    s_st_pair_value[i][0] = '\0';
}

/* Two lines, or one in the middle: a row of the list as it always was. */
static void story_row_lines(unsigned i, int8_t mode)
{
    if (s_st_row[i].mode == mode) return;
    lv_obj_t *const name = s_st_name[i];
    if (s_st_row[i].mode == ST_ROW_PAIR) {
        const lv_font_t *const f = font_of(PS_TYPE_BODY);
        story_unpair(i);
        if (lv_obj_get_style_text_font(name, LV_PART_MAIN) != f) {
            lv_obj_set_style_text_font(name, f, 0);
        }
        lv_obj_set_size(name, s_st_txt_w[i], lv_font_get_line_height(f));
    }
    s_st_row[i].mode = mode;
    lv_obj_align(name, LV_ALIGN_LEFT_MID, STORY_PAD + s_st_in[i],
                 mode == ST_ROW_SOLO ? 0 : STORY_NAME_OY);
}

static int16_t story_text_w(const char *s, ps_type_t t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, font_of(t), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int16_t)sz.x;
}

/* A LABEL AT THE LEFT, ITS VALUE LARGE AT THE RIGHT EDGE.
 *
 * What a detector measured, or what a setting is set to. How the two share
 * the line is the design system's rule (ph_pair_fit), given the widths as
 * these faces draw them. Nothing is measured, and nothing is written, on a
 * paint that says what the last one said: a row of readings is repainted
 * twenty times a second and changes about once.
 *
 * `column` is the room the two have between them and `edge` is how far the
 * value stops from the card's right edge - further on a page with chevrons,
 * so that every value on the page ends in one place. */
static void story_pair(unsigned i, const char *label, const char *value,
                       int16_t column, int16_t edge, uint32_t rgb)
{
    lv_obj_t *const lab = s_st_name[i], *const val = s_st_val[i];
    if (!lab || !val) return;
    const bool fresh = (s_st_row[i].mode != ST_ROW_PAIR);
    const bool new_label = fresh || strcmp(s_st_pair_label[i], label) != 0;
    const bool new_value = fresh || strcmp(s_st_pair_value[i], value) != 0;
    if (new_label || new_value || s_st_row[i].column != column ||
        s_st_row[i].edge != edge) {
        const int16_t lw[2] = { story_text_w(label, PS_TYPE_BODY),
                                story_text_w(label, PS_TYPE_LABEL) };
        const int16_t vw[2] = { story_text_w(value, PS_TYPE_TITLE),
                                story_text_w(value, PS_TYPE_BODY) };
        ph_pair_fit_t fit;
        ph_pair_fit(column, lw, vw, &fit);
        const lv_font_t *const lf = font_of(fit.label_type);
        const lv_font_t *const vf = font_of(fit.value_type);

        if (fresh) {
            /* A caption is ours and is shortened with dots if it must be;
             * it never crawls across the card the way a name may. */
            if (lv_label_get_long_mode(lab) != LV_LABEL_LONG_DOT) {
                lv_label_set_long_mode(lab, LV_LABEL_LONG_DOT);
            }
            lv_obj_align(lab, LV_ALIGN_LEFT_MID, STORY_PAD + s_st_in[i], 0);
            show(val, true);
        }
        if (fresh || s_st_row[i].label_ty != (int8_t)fit.label_type ||
            s_st_row[i].label_w != fit.label_w) {
            if (lv_obj_get_style_text_font(lab, LV_PART_MAIN) != lf) {
                lv_obj_set_style_text_font(lab, lf, 0);
            }
            /* Both ways, always: a label free to grow downwards wraps
             * instead of shortening (see the build of these labels). */
            lv_obj_set_size(lab, fit.label_w, lv_font_get_line_height(lf));
        }
        if (new_label) {
            lv_label_set_text(lab, label);
            snprintf(s_st_pair_label[i], sizeof s_st_pair_label[i], "%s", label);
        }
        if (fresh || s_st_row[i].value_ty != (int8_t)fit.value_type ||
            s_st_row[i].value_w != fit.value_w) {
            if (lv_obj_get_style_text_font(val, LV_PART_MAIN) != vf) {
                lv_obj_set_style_text_font(val, vf, 0);
            }
            lv_obj_set_size(val, fit.value_w, lv_font_get_line_height(vf));
        }
        if (fresh || s_st_row[i].edge != edge) {
            lv_obj_align(val, LV_ALIGN_RIGHT_MID, -(edge + s_st_in[i]), 0);
        }
        if (new_value) {
            lv_label_set_text(val, value);
            snprintf(s_st_pair_value[i], sizeof s_st_pair_value[i], "%s", value);
        }
        s_st_row[i].mode = ST_ROW_PAIR;
        s_st_row[i].label_ty = (int8_t)fit.label_type;
        s_st_row[i].value_ty = (int8_t)fit.value_type;
        s_st_row[i].label_w = fit.label_w;
        s_st_row[i].value_w = fit.value_w;
        s_st_row[i].column = column;
        s_st_row[i].edge = edge;
    }
    /* WHITE IS WHAT IS READ; ITS CAPTION IS SOFTER.
     *
     * On every other row of these cards the white line is the content: a
     * name, a sentence. Here the content is the value, so the label beside
     * it is set in the colour of supporting text - otherwise two white
     * phrases a few pixels apart read as one ("Battery on screen when
     * low"). Every paint, so a change of theme is followed. */
    set_fg(lab, C_DIM);
    set_fg(val, rgb);
}

static void story_layout(int shape)
{
    if (shape != STORY_TILES && (shape < 1 || shape > PHAROS_HUD_ROWS)) {
        shape = PHAROS_HUD_ROWS;
    }
    if (s_st_shape == shape || !s_st_card[0]) return;
    s_st_shape = (int8_t)shape;
    const bool tiles = (shape == STORY_TILES);
    const unsigned n = tiles ? PHAROS_HUD_ROWS : (unsigned)shape;
    const int inner = TILE_W - 2 * TILE_PAD;
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        lv_obj_t *const card = s_st_card[i];
        row_press(card, false);
        show(s_zone_row[i], s_zones_detail == 1 && i < n);
        /* Whatever the row was, it is laid out afresh as two lines; the
         * painter makes it one line, or a label and its value, again. */
        story_unpair(i);
        s_st_row[i].mode = ST_ROW_TWO;
        if (tiles) {
            const int dx = ((i & 1u) ? 1 : -1) * (TILE_W + TILE_GAP) / 2;
            const int dy = TILE_Y0 + ((i >> 1) ? 1 : -1) * (TILE_H + TILE_GAP) / 2;
            lv_obj_set_size(card, TILE_W, TILE_H);
            lv_obj_align(card, LV_ALIGN_CENTER, dx, dy);
            lv_obj_set_style_radius(card, TILE_R, 0);
            /* The bar becomes the fill: it is sized by pharos_hud_tiles. */
            lv_obj_set_style_radius(s_st_bar[i], TILE_R, 0);
            /* Laid over the tile, not painted instead of it: the tile's own
             * colour shows through the fill. */
            lv_obj_set_style_bg_opa(s_st_bar[i], TILE_LIT, 0);
            lv_obj_set_size(s_st_bar[i], TILE_W, TILE_H);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 0, 0);

            lv_obj_set_width(s_st_kick[i], inner);
            lv_obj_align(s_st_kick[i], LV_ALIGN_TOP_LEFT, TILE_PAD, 15);
            lv_obj_set_style_text_font(s_st_name[i], font_of(PS_TYPE_TITLE), 0);
            lv_obj_set_size(s_st_name[i], inner,
                            lv_font_get_line_height(font_of(PS_TYPE_TITLE)));
            lv_obj_align(s_st_name[i], LV_ALIGN_TOP_LEFT, TILE_PAD, 37);
            /* A tile places its value itself: no list rule moves it. */
            s_st_in[i] = 0;
            lv_obj_set_width(s_st_age[i], inner);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_align(s_st_age[i], LV_ALIGN_BOTTOM_LEFT, TILE_PAD, -15);
            show(s_st_chev[i], false);

            lv_obj_set_size(s_zone_row[i], TILE_W + TILE_GAP, TILE_H + TILE_GAP);
            lv_obj_align(s_zone_row[i], LV_ALIGN_CENTER, dx, dy);
        } else {
            /* A slot past the end of a short list keeps its place in the
             * full stack: it is hidden, and has to be somewhere. */
            const bool used = (i < n);
            const int dy = used ? row_dy_n(i, n) : row_dy_n(i, PHAROS_HUD_ROWS);
            const int w = used ? row_w_n(i, n) : row_w(i);
            /* THE CARDS FOLLOW THE GLASS; WHAT IS IN THEM DOES NOT.
             *
             * A wider card with its text at its own edge starts that text
             * thirty pixels left of the row above, and a list whose lines
             * start in two places reads as two lists. Every row's bar, text
             * and chevron sit where the narrowest row's would: the card
             * grows outwards past them. */
            const int wmin = used ? row_w_n(0, n) : w;
            const int in = (w - wmin) / 2;
            /* The same sums as ph_list_text_w(), which the host suite holds
             * a lens' longest row against. */
            s_st_txt_w[i] = (int16_t)(wmin - STORY_PAD - STORY_AGE_W - STORY_CHEV_W - 16);
            /* A fact has no age and no chevron: its text starts in the
             * shared column and may run on to its own card's edge. */
            s_st_full_w[i] = (int16_t)(wmin + in - STORY_PAD - 14);
            /* The name goes back under its kicker; the painter lifts it to
             * the middle again for a row that has none. */
            s_st_in[i] = (int16_t)in;
            lv_obj_set_size(card, w, PS_CARD_H);
            lv_obj_align(card, LV_ALIGN_CENTER, 0, dy);
            lv_obj_set_style_radius(card, ROW_R, 0);
            lv_obj_set_style_radius(s_st_bar[i], 3, 0);
            lv_obj_set_style_bg_opa(s_st_bar[i], LV_OPA_COVER, 0);
            /* A tile that was not lit hid it; a row always wears it. */
            show(s_st_bar[i], true);
            lv_obj_set_size(s_st_bar[i], 5, PS_CARD_H - 16);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8 + in, 0);

            lv_obj_set_width(s_st_kick[i], s_st_txt_w[i]);
            lv_obj_align(s_st_kick[i], LV_ALIGN_LEFT_MID, STORY_PAD + in, STORY_KICK_OY);
            lv_obj_set_style_text_font(s_st_name[i], font_of(PS_TYPE_BODY), 0);
            lv_obj_set_size(s_st_name[i], s_st_txt_w[i],
                            lv_font_get_line_height(font_of(PS_TYPE_BODY)));
            lv_obj_align(s_st_name[i], LV_ALIGN_LEFT_MID, STORY_PAD + in, STORY_NAME_OY);
            lv_obj_set_width(s_st_age[i], STORY_AGE_W);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_align(s_st_age[i], LV_ALIGN_RIGHT_MID, -(STORY_CHEV_W + 10) - in, 0);
            lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10 - in, 0);

            lv_obj_set_size(s_zone_row[i], ROW_W_MAX + 12, PS_CARD_H + PS_CARD_GAP);
            lv_obj_align(s_zone_row[i], LV_ALIGN_CENTER, 0, dy);
        }
    }
}

/* ---- STORY ------------------------------------------------------------ */

void pharos_hud_story(const char *title, const char *summary,
                      const struct pharos_hud_story_row *rows, unsigned n,
                      unsigned page, unsigned pages, uint8_t mood,
                      const char *hint)
{
    if (!s_built) return;
    page_show(PAGE_STORY);
    if (n > PHAROS_HUD_ROWS) n = PHAROS_HUD_ROWS;
    story_layout((pages <= 1u && n >= 1u) ? (int)n : PHAROS_HUD_ROWS);
    toast_tick();
    const bool empty = (n == 0 && page == 0);
    /* The same page serves WHAT I FOUND, the quick settings and the
     * detector list - one card design, one set of touch targets. */
    set_title_fit(s_st_title, PH_STORY_TITLE_Y, title ? title : "What I found");

    /* Not through the typesetter: on WHO AND WHAT this line is the name of
     * the thing, which is drawn as it was heard. */
    set_line_fit(s_st_sum, PH_STORY_SUM_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 summary ? summary : "");
    show(s_st_sum, !empty);
    /* Where a value ends: short of the chevrons if any row on the page has
     * one, so a page of settings and a reading among them still line up. */
    bool doors = false;
    for (unsigned i = 0; i < n; i++) {
        doors = doors || !rows[i].plain;
    }
    const int16_t pair_edge = doors ? PH_PAIR_EDGE_DOOR : PH_PAIR_EDGE;
    const int16_t pair_w = ph_list_pair_w((unsigned)s_st_shape, doors);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const bool have = (i < n);
        show(s_st_card[i], have);
        s_st_still[i] = have && rows[i].still;
        if (!have) continue;
        const uint32_t c = rows[i].rgb;
        set_bg(s_st_card[i], ps_tint(c, 16));
        set_bg(s_st_bar[i], c);
        show(s_st_chev[i], !rows[i].plain);
        if (rows[i].value && rows[i].value[0]) {
            /* A label and its value: one line, and nothing over or beside
             * it but the chevron. */
            set_text(s_st_kick[i], "");
            set_text(s_st_age[i], "");
            story_pair(i, rows[i].name ? rows[i].name : "", rows[i].value,
                       pair_w, pair_edge, rows[i].value_rgb);
            continue;
        }
        const bool kicked = rows[i].kicker && rows[i].kicker[0];
        const bool aside = rows[i].age && rows[i].age[0];
        /* A ROW WITH ONE LINE HAS IT IN THE MIDDLE.
         *
         * A detector's row can be a whole sentence with no label over it
         * ("4 drop clients if hit"). Left where a name sits under its
         * kicker it hung in the lower half of an otherwise empty card. */
        story_row_lines(i, kicked ? ST_ROW_TWO : ST_ROW_SOLO);
        set_text(s_st_kick[i], kicked ? rows[i].kicker : "");
        set_fg(s_st_kick[i], c);
        set_text(s_st_name[i], rows[i].name ? rows[i].name : "");
        set_text(s_st_age[i], aside ? rows[i].age : "");
        {
            /* Only a row with nothing at its right edge may run on to it:
             * a fact with a reading beside it stops short of the reading.
             * Both lines, so a detector's long label is not cut where a
             * reading would have been. */
            const int16_t want = (rows[i].plain && !aside) ? s_st_full_w[i]
                                                           : s_st_txt_w[i];
            if (lv_obj_get_width(s_st_name[i]) != want) {
                lv_obj_set_width(s_st_name[i], want);
            }
            if (lv_obj_get_width(s_st_kick[i]) != want) {
                lv_obj_set_width(s_st_kick[i], want);
            }
        }
    }
    char foot[24];
    if (pages > 1) {
        snprintf(foot, sizeof foot, "page %u of %u", page + 1u, pages);
    } else {
        foot[0] = '\0';
    }
    set_text(s_st_foot, foot);
    set_text_ours(s_st_hint, hint ? hint
                        : empty ? "hold to go back" : "tap one for the full story");
    lv_obj_align(s_st_hint, LV_ALIGN_CENTER, 0,
                 empty ? PH_STORY_HINT_Y : PH_STORY_HINT_Y);

    show(s_st_keeper, empty);
    show(s_st_e1, empty);
    show(s_st_e2, empty);
    show(s_st_e3, empty);
    show(s_st_foot, !empty);
    if (empty) {
        const ph_mood_t m = (mood < PH_MOOD_N) ? (ph_mood_t)mood : PH_MOOD_READ_A;
        keeper_mood(s_st_keeper, PH_KEEPER_VIEW_STORY, s_current, m);
    }
}

/* ---- QUICK SETTINGS ---------------------------------------------------- */

void pharos_hud_tiles(const char *title, const char *summary,
                      const struct pharos_hud_tile tiles[PHAROS_HUD_TILES],
                      const char *hint)
{
    if (!s_built || !tiles) return;
    page_show(PAGE_STORY);
    story_layout(STORY_TILES);
    toast_tick();
    set_title_fit(s_st_title, PH_STORY_TITLE_Y, title ? title : "");
    set_line_fit_ours(s_st_sum, PH_STORY_SUM_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                      summary ? summary : "");
    show(s_st_sum, true);
    for (unsigned i = 0; i < PHAROS_HUD_TILES; i++) {
        const struct pharos_hud_tile *t = &tiles[i];
        const uint32_t c = t->rgb;
        const unsigned lit = t->lit > 100u ? 100u : t->lit;
        show(s_st_card[i], true);
        set_bg(s_st_card[i], ps_tint(c, 13));
        /* THE FILL. A level reads as a level: the lit part of the tile is
         * as wide as the setting is high. It is never narrower than its own
         * rounded ends, or a low level would be drawn as a sliver. */
        show(s_st_bar[i], lit > 0u);
        if (lit > 0u) {
            int w = (int)(TILE_W * lit / 100u);
            if (w < 2 * TILE_R) w = 2 * TILE_R;
            if (lv_obj_get_width(s_st_bar[i]) != w) {
                lv_obj_set_width(s_st_bar[i], w);
            }
            set_bg(s_st_bar[i], c);
        }
        set_text(s_st_kick[i], t->label ? t->label : "");
        set_fg(s_st_kick[i], c);
        set_text_ours(s_st_name[i], t->value ? t->value : "");
        set_text_ours(s_st_age[i], t->note ? t->note : "");
    }
    set_text(s_st_foot, "");
    set_text_ours(s_st_hint, hint ? hint : "");
    show(s_st_keeper, false);
    show(s_st_e1, false);
    show(s_st_e2, false);
    show(s_st_e3, false);
    show(s_st_foot, false);
}

/* ---- building it ------------------------------------------------------ */

/* One card of the list: its bar, its two lines, its age, its chevron and the
 * reading that takes their place. */
static void story_row_build(lv_obj_t *p, unsigned i)
{
    const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
    /* The full page of four - the row zones' own geometry, see
     * s_zone_row. story_layout() moves them for a shorter list. */
    const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP)
                 + PS_CARD_H / 2 + 8;
    const int w = row_w(i);
    s_st_card[i] = mk_surface(p, w, PS_CARD_H, 0, dy, C_TRACK2,
                              LV_OPA_COVER, 18);
    s_st_bar[i] = mk_surface(s_st_card[i], 5, PS_CARD_H - 16, 0, 0,
                             C_ACCENT, LV_OPA_COVER, 3);
    lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8, 0);

    const int age_w = PH_LIST_ASIDE_W, pad = PH_LIST_PAD,
              chev_w = PH_LIST_CHEV_W;
    const int txt_w = w - pad - age_w - chev_w - 16;
    /* A fact has no age and no chevron, so its value gets the
     * whole card: more of a long name shows before it scrolls. */
    s_st_txt_w[i] = (int16_t)txt_w;
    s_st_full_w[i] = (int16_t)(w - pad - 14);
    s_st_kick[i] = lv_label_create(s_st_card[i]);
    s_st_name[i] = lv_label_create(s_st_card[i]);
    lv_obj_t *const two[2] = { s_st_kick[i], s_st_name[i] };
    /* The name is what the row is for, and is set a step larger
     * than everything around it. */
    const ps_type_t ty[2] = { PS_TYPE_MICRO, PS_TYPE_BODY };
    const int oy[2] = { STORY_KICK_OY, STORY_NAME_OY };
    for (unsigned k = 0; k < 2; k++) {
        lv_obj_remove_flag(two[k], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(two[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_text_font(two[k], font_of(ty[k]), 0);
        lv_obj_set_style_text_color(two[k], lv_color_hex(C_TEXT), 0);
        /* WIDTH ALONE IS NOT ENOUGH - SET THE HEIGHT TOO.
         *
         * LV_LABEL_LONG_DOT is documented as "break the text and
         * write dots in the last line". BREAK means wrap: with an
         * auto height the label grows to two lines and dots the
         * second, which is how "unclassified" once appeared on a
         * PROBE row as "unclassifi" with a stray "e" floating out
         * of the card. A height pinned to one line leaves it no
         * room to wrap into, so it is cut horizontally; and a cell
         * whose height cannot change never moves the invalidated
         * region (lesson 3). */
        lv_obj_set_size(two[k], txt_w, lv_font_get_line_height(font_of(ty[k])));
        /* The kicker is ours and short; the name is the world's
         * (a network, a device) and scrolls when it is long. */
        lv_label_set_long_mode(two[k], k ? LV_LABEL_LONG_SCROLL_CIRCULAR
                                         : LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(two[k], LV_TEXT_ALIGN_LEFT, 0);
        lv_label_set_text(two[k], "");
        lv_obj_align(two[k], LV_ALIGN_LEFT_MID, pad, oy[k]);
    }
    s_st_age[i] = lv_label_create(s_st_card[i]);
    lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(s_st_age[i], font_of(PS_TYPE_MICRO), 0);
    lv_obj_set_style_text_color(s_st_age[i], lv_color_hex(C_DIM), 0);
    lv_obj_set_size(s_st_age[i], age_w,
                    lv_font_get_line_height(font_of(PS_TYPE_MICRO)));
    lv_label_set_long_mode(s_st_age[i], LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(s_st_age[i], "");
    lv_obj_align(s_st_age[i], LV_ALIGN_RIGHT_MID, -(chev_w + 10), 0);
    s_st_chev[i] = lv_label_create(s_st_card[i]);
    lv_obj_remove_flag(s_st_chev[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(s_st_chev[i], font_of(PS_TYPE_BODY), 0);
    lv_obj_set_style_text_color(s_st_chev[i], lv_color_hex(C_DIMMER), 0);
    lv_label_set_text(s_st_chev[i], HUD_CHEVRON);
    lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10, 0);
    /* A reading, when the row is a label and its value. Every style
     * it will ever change is given here, while the page is being
     * built into external memory: a style first set at paint time
     * is a small allocation from the heap the radio needs. */
    s_st_val[i] = lv_label_create(s_st_card[i]);
    lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(s_st_val[i], font_of(PS_TYPE_TITLE), 0);
    lv_obj_set_style_text_color(s_st_val[i], lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_align(s_st_val[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(s_st_val[i], LV_LABEL_LONG_CLIP);
    lv_obj_set_size(s_st_val[i], 40,
                    lv_font_get_line_height(font_of(PS_TYPE_TITLE)));
    lv_label_set_text(s_st_val[i], "");
    lv_obj_align(s_st_val[i], LV_ALIGN_RIGHT_MID, -PH_PAIR_EDGE, 0);
    show(s_st_val[i], false);
    show(s_st_card[i], false);
}

static void story_build(void)
{
    lv_obj_t *p = s_page[PAGE_STORY];
    s_st_title = mk_label(p, PS_TYPE_TITLE, C_ACCENT, 0, PH_STORY_TITLE_Y, "What I found");
    s_st_sum   = mk_label(p, PS_TYPE_MICRO, C_DIM, 0, PH_STORY_SUM_Y, "");
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        story_row_build(p, i);
    }
    s_st_foot = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_STORY_FOOT_Y, "");
    s_st_hint = mk_label(p, PS_TYPE_MICRO, C_ACCENT, 0, PH_STORY_HINT_Y, "");

    s_st_keeper = lv_image_create(p);
    lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show(s_st_keeper, PH_KEEPER_VIEW_STORY, PH_MOOD_READ_A);
    lv_obj_align(s_st_keeper, LV_ALIGN_CENTER, 0, PH_STORY_KEEPER_Y);
    float_start(s_st_keeper);
    s_st_e1 = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_STORY_E1_Y, "Nothing yet");
    s_st_e2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y,
                       "I\xE2\x80\x99m listening, and I\xE2\x80\x99ll");
    s_st_e3 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y + 24,
                       "tell you the moment I do.");
}
