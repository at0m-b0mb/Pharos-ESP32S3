/* Pharos HUD - hud_browse.inc
 *
 * THE DRAWER: one detector at a time, with its picture and what it does.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- BROWSE ----------------------------------------------------------- */

void pharos_hud_browse_family(int dom)
{
    if (!s_built) return;
    s_b_dom = dom;
    pharos_keeper_show_family(s_b_pic, PH_KEEPER_VIEW_BROWSE, (ph_domain_t)dom);
}

/* Split a summary onto two fixed lines at a word boundary. Fixed lines rather
 * than wrapping is lesson 3; splitting on a space rather than mid-word is
 * because "detec / tor" reads as a rendering fault. */
/* TWO LINES, EACH BUDGETED FOR WHERE IT IS ACTUALLY DRAWN.
 *
 * This took ONE cap and used it for both lines, and the caller measured it at
 * the first line's height. On a round panel the second line sits lower, where
 * the chord is shorter: 27 characters at PS_Y_ACTION against 20 at
 * PS_Y_ACTION2. So any second line between 21 and 27 characters was budgeted
 * as if it fitted and then silently ellipsized by the renderer underneath.
 *
 * Photographed on the Vigil face: "Trackers nearby, which is ordinary in a
 * public place" came out as "Trackers nearby, which is" over "ordinary in
 * a." - cut once by the splitter and again by the label, landing on a
 * sentence that reads as a broken screen rather than as advice.
 *
 * Each line now carries its own cap, and the break is chosen in proportion
 * to them rather than at the middle, so the wider line takes the larger
 * share. */
static void split_two(const char *s, unsigned cap_a, unsigned cap_b,
                      char *a, unsigned an, char *b, unsigned bn)
{
    a[0] = b[0] = '\0';
    if (!s || !*s) return;
    if (cap_a == 0u || cap_b == 0u) return;
    const unsigned len = (unsigned)strlen(s);
    if (len <= cap_a) { snprintf(a, an, "%s", s); return; }

    unsigned cut = cap_a;
    while (cut > 0 && s[cut] != ' ') cut--;
    if (cut == 0) cut = cap_a; /* one very long word: hard-cut it */

    /* Break at the space nearest the point that fills both lines equally,
     * among those where each side fits the line it will be drawn on.
     * Filling the first line to the brim instead stranded a single word
     * underneath it - "access point - tap for the" over "list". */
    {
        const unsigned mid =
            (unsigned)(((uint32_t)len * cap_a) / (cap_a + cap_b));
        unsigned best = 0;
        unsigned best_d = (unsigned)-1;
        for (unsigned i = 1; i < len; i++) {
            if (s[i] != ' ') continue;
            const unsigned first = i;             /* characters before it */
            const unsigned second = len - i - 1u; /* characters after it  */
            if (first > cap_a || second > cap_b) continue;
            const unsigned d = (i > mid) ? (i - mid) : (mid - i);
            if (d < best_d) { best_d = d; best = i; }
        }
        if (best) cut = best;
    }

    unsigned na = cut < an - 1 ? cut : an - 1;
    memcpy(a, s, na); a[na] = '\0';

    const char *rest = s + cut + (s[cut] == ' ' ? 1 : 0);
    snprintf(b, bn, "%.*s", (int)(bn - 1), rest);
    /* If the tail still will not fit, ellipsize rather than clip mid-glyph.
     * It is measured against the line it is DRAWN on, so the ellipsis lands
     * where the reader can see it was cut. */
    if (strlen(b) > cap_b && cap_b + 1u < bn) {
        b[cap_b - 1] = '.'; b[cap_b] = '.'; b[cap_b + 1] = '\0';
    }
}

void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb)
{
    if (!s_built) return;
    page_show(PAGE_BROWSE);
    toast_tick();

    set_text_fit_r(s_b_name, PS_TYPE_TITLE, PH_DRAWER_NAME_Y, PS_INNER_R, name);
    set_fg(s_b_name, C_TEXT);

    char l1[40], l2[40];
    unsigned cap = ps_capacity(PS_TYPE_LABEL, PH_DRAWER_L2_Y + 8, PS_INNER_R);
    if (cap > 39u) cap = 39u;
    split_two(summary, cap, cap, l1, sizeof l1, l2, sizeof l2);
    set_text(s_b_l1, l1);
    set_text(s_b_l2, l2);

    char pos[40];
    snprintf(pos, sizeof pos, "%s \xC2\xB7 %u of %u", team ? team : "",
             index + 1u, total);
    set_text(s_b_pos, pos);

    set_bg(s_b_go, rgb ? rgb : C_ACCENT);
    set_arc_rgb(s_b_rim, rgb ? rgb : C_ACCENT);
    set_text(s_b_go_txt, "START");
}

/* ---- building it ------------------------------------------------------ */

/* The answer to "I don't know what this device does". You read what a
 * tool is for BEFORE you start it, so this page leads with plain English
 * and keeps the evocative name subordinate to it. KARMA, SQUALL and
 * MIRAGE tell a newcomer nothing; "is a rogue AP answering for networks
 * it does not have" tells them everything. */
static void browse_build(void)
{
    lv_obj_t *p = s_page[PAGE_BROWSE];
    /* A full rim in the tool's own colour. The browse card was a lot of
     * black around a little text; this gives each of the twenty-one an
     * identity you register before reading the name, and costs one arc. */
    s_b_rim      = mk_arc(p, PS_RING_R * 2 + 12, 3, C_ACCENT, 100, 135, 270);
    /* A PICTURE, A NAME, WHAT IT DOES, START.
     *
     * The card was a coloured pill reading "watch", a name nobody knew,
     * and two lines. It leads with a picture now - the keeper holding
     * the kit of this detector's family - so the drawer reads at a
     * glance: the antenna ones listen to Wi-Fi, the headphones to
     * Bluetooth, the ear trumpet to sound. Two fixed lines rather than a
     * wrapping block: lesson 3. */
    s_b_pic = lv_image_create(p);
    lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show_family(s_b_pic, PH_KEEPER_VIEW_BROWSE, PH_DOM_SYSTEM);
    lv_image_set_scale(s_b_pic, 160); /* 256 = 1:1 */
    lv_obj_align(s_b_pic, LV_ALIGN_CENTER, 0, PH_DRAWER_PIC_Y);
    s_b_kind     = mk_surface(p, 132, 32, 0, -150, C_TRACK, LV_OPA_COVER, 16);
    show(s_b_kind, false);
    s_b_kind_txt = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
    show(s_b_kind_txt, false);
    s_b_name     = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_DRAWER_NAME_Y, "");
    s_b_l1 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L1_Y, "");
    s_b_l2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L2_Y, "");
    s_b_pos      = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
    s_b_go       = mk_surface(p, 190, 56, 0, 130, C_ACCENT, LV_OPA_COVER, 28);
    s_b_go_txt   = mk_label(p, PS_TYPE_BODY, PS_VOID, 0, 130, "START");
}
