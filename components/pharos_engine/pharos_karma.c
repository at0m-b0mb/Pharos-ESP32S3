#include "pharos_karma.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static bool name_eq(const pk_ssid_t *s, const char *ssid, uint8_t len)
{
    return s->len == len && memcmp(s->name, ssid, len) == 0;
}

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

static bool mac_is_zero(const uint8_t *a)
{
    for (int i = 0; i < 6; i++) {
        if (a[i]) return false;
    }
    return true;
}

void pk_reset(pk_engine_t *e)
{
    if (e) {
        memset(e, 0, sizeof(*e));
    }
}

/* Different non-empty names this one address has beaconed. */
static unsigned names_beaconed(const pk_responder_t *r)
{
    unsigned n = 0;
    for (unsigned k = 0; k < r->n_ssids; k++) {
        if (r->ssids[k].beaconed) {
            n++;
        }
    }
    return n;
}

/* What a row holds AGAINST its radio: the names it answered for without
 * announcing them the way an access point does. Nought for every honest
 * access point that has been heard beaconing. */
static unsigned row_evidence(const pk_responder_t *r)
{
    const bool parade = names_beaconed(r) >= PK_PARADE_NAMES;
    unsigned n = 0;
    for (unsigned k = 0; k < r->n_ssids; k++) {
        if (r->ssids[k].answered && (!r->ssids[k].beaconed || parade)) {
            n++;
        }
    }
    return n;
}

/* `answering`: the radio is being admitted because it ANSWERED a probe.
 *
 * The table holds 16 radios and every access point that beacons takes a
 * row, so on an ordinary street it was full of honest beaconers within a
 * minute - and the one radio this engine exists to find, arriving later
 * and answering probes, was turned away at the door. A full table now
 * gives up its least-heard row that has never answered anything to a radio
 * that has: what is lost is one distant beaconer's "I announce this name",
 * what is kept is the ability to see the attack at all. A radio that only
 * beacons is still refused when the table is full, as before.
 *
 * AND WHEN EVERY ROW HAS ANSWERED SOMETHING. Access points answer probes all
 * day - one phone's scan and each of them has - so sixteen ordinary ones
 * made the table permanent, and the bait radio arriving next was turned
 * away exactly as before. The newcomer then takes the row with the least
 * held against it: fewest names answered without a proper announcement,
 * then fewest names, then fewest answers. An honest row's evidence is
 * nought and a radio being built up as a suspect is by definition not the
 * least, so the row the verdict is about is never the one given up. */
static pk_responder_t *responder_admit(pk_engine_t *e, const uint8_t bssid[6],
                                       bool answering)
{
    for (unsigned i = 0; i < e->n_responders; i++) {
        if (e->responders[i].in_use && mac_eq(e->responders[i].bssid, bssid)) {
            return &e->responders[i];
        }
    }
    pk_responder_t *r = NULL;
    if (e->n_responders < PK_MAX_RESPONDERS) {
        r = &e->responders[e->n_responders++];
    } else if (answering) {
        for (unsigned i = 0; i < e->n_responders; i++) {
            pk_responder_t *c = &e->responders[i];
            if (c->responses == 0u && (!r || c->beacons < r->beacons)) {
                r = c;
            }
        }
        if (!r) {
            unsigned r_ev = 0;
            for (unsigned i = 0; i < e->n_responders; i++) {
                pk_responder_t *c = &e->responders[i];
                const unsigned ev = row_evidence(c);
                if (!r || ev < r_ev ||
                    (ev == r_ev && (c->n_ssids < r->n_ssids ||
                                    (c->n_ssids == r->n_ssids &&
                                     c->responses < r->responses)))) {
                    r = c;
                    r_ev = ev;
                }
            }
        }
    }
    if (!r) {
        return NULL;
    }
    memset(r, 0, sizeof(*r));
    memcpy(r->bssid, bssid, 6);
    r->in_use = true;
    return r;
}

static pk_ssid_t *ssid_slot(pk_responder_t *r, const char *ssid, uint8_t len)
{
    if (len == 0 || len > PK_SSID_MAX) {
        return NULL;
    }
    for (unsigned i = 0; i < r->n_ssids; i++) {
        if (name_eq(&r->ssids[i], ssid, len)) {
            return &r->ssids[i];
        }
    }
    if (r->n_ssids >= PK_MAX_SSIDS) {
        /* Out of slots. A KARMA responder will blow past this quickly, which
         * is itself informative, so record the overflow rather than dropping
         * the fact on the floor. */
        r->overflow = true;
        return NULL;
    }
    pk_ssid_t *s = &r->ssids[r->n_ssids++];
    memset(s, 0, sizeof(*s));
    memcpy(s->name, ssid, len);
    s->name[len] = '\0';
    s->len = len;
    return s;
}

void pk_observe_probe(pk_engine_t *e, const char *ssid, uint8_t len, uint64_t t_us)
{
    if (!e) {
        return;
    }
    e->probes_seen++;
    if (!ssid || len == 0 || len > PK_SSID_MAX) {
        return; /* wildcard probe: names nothing, so nothing to echo */
    }
    pk_recent_t *slot = &e->recent[e->recent_head % PK_MAX_RECENT];
    memcpy(slot->name, ssid, len);
    slot->name[len] = '\0';
    slot->len = len;
    slot->t_us = t_us;
    e->recent_head++;
}

/* Was this exact name asked for shortly before t_us? */
static bool recently_probed(const pk_engine_t *e, const char *ssid, uint8_t len,
                            uint64_t t_us)
{
    for (unsigned i = 0; i < PK_MAX_RECENT; i++) {
        const pk_recent_t *r = &e->recent[i];
        if (r->len != len || r->len == 0) {
            continue;
        }
        if (memcmp(r->name, ssid, len) != 0) {
            continue;
        }
        if (t_us >= r->t_us && (t_us - r->t_us) <= PK_ECHO_WINDOW_US) {
            return true;
        }
    }
    return false;
}

/* A beacon that does not say its network's name: the name left out, or
 * sent as that many zero bytes. Both are in use. */
static bool name_withheld(const char *ssid, uint8_t len)
{
    if (!ssid || len == 0) {
        return true;
    }
    for (uint8_t i = 0; i < len; i++) {
        if (ssid[i]) {
            return false;
        }
    }
    return true;
}

void pk_observe_beacon(pk_engine_t *e, const uint8_t bssid[6], const char *ssid,
                       uint8_t len, int8_t rssi, uint8_t channel, uint64_t t_us)
{
    (void)t_us;
    if (!e || !bssid || mac_is_zero(bssid)) {
        return;
    }
    pk_responder_t *r = responder_admit(e, bssid, false);
    if (!r) {
        return;
    }
    r->beacons++;
    r->rssi = rssi;
    r->channel = channel;
    if (name_withheld(ssid, len)) {
        /* A hidden network: see PK_NOTE_HIDDEN. Zeros are not a name. */
        if (r->hidden_beacons < 0xFFFFu) {
            r->hidden_beacons++;
        }
        return;
    }
    pk_ssid_t *s = ssid_slot(r, ssid, len);
    if (s) {
        /* Announced unprompted. This is the thing a KARMA responder cannot
         * do for a name it has not been asked about. */
        s->beaconed = true;
    }
}

void pk_observe_response(pk_engine_t *e, const uint8_t bssid[6], const char *ssid,
                         uint8_t len, int8_t rssi, uint8_t channel, uint64_t t_us)
{
    if (!e || !bssid || mac_is_zero(bssid)) {
        return;
    }
    e->responses_seen++;
    pk_responder_t *r = responder_admit(e, bssid, true);
    if (!r) {
        return;
    }
    r->responses++;
    r->rssi = rssi;
    r->channel = channel;
    pk_ssid_t *s = ssid_slot(r, ssid, len);
    if (!s) {
        return;
    }
    s->answered = true;
    if (recently_probed(e, ssid, len, t_us)) {
        s->echoed = true;
    }
}

/* Does a DIFFERENT radio beacon this name? See PK_FAM_IMPOSTOR: this turns an
 * absence claim into a contradiction between two things we actually heard. */
static bool beaconed_elsewhere(const pk_engine_t *e, const pk_responder_t *self,
                               const pk_ssid_t *want)
{
    for (unsigned i = 0; i < e->n_responders; i++) {
        const pk_responder_t *o = &e->responders[i];
        if (!o->in_use || o == self) {
            continue;
        }
        for (unsigned k = 0; k < o->n_ssids; k++) {
            const pk_ssid_t *s = &o->ssids[k];
            if (s->beaconed && s->len == want->len &&
                memcmp(s->name, want->name, want->len) == 0) {
                return true;
            }
        }
    }
    return false;
}

/* ---- ONE ADDRESS FOR EVERY NAME: see PK_LONE_RADIOS ------------------- */

/* A radio heard answering and never heard announcing anything, named or
 * not. */
static bool is_lone(const pk_responder_t *r)
{
    return r->in_use && r->beacons == 0u && r->responses > 0u;
}

/* A name such a radio answered for right after it was asked, that no radio
 * here announces. */
static bool lone_name(const pk_engine_t *e, const pk_responder_t *r, const pk_ssid_t *s)
{
    return s->answered && s->echoed && !beaconed_elsewhere(e, r, s);
}

/* Lone radios on one channel, the different names between them, and the
 * loudest of them. */
static unsigned lone_on_channel(const pk_engine_t *e, uint8_t channel, unsigned *names,
                                const pk_responder_t **loudest)
{
    unsigned radios = 0;
    *names = 0;
    *loudest = NULL;
    for (unsigned i = 0; i < e->n_responders; i++) {
        const pk_responder_t *r = &e->responders[i];
        if (!is_lone(r) || r->channel != channel) {
            continue;
        }
        bool any = false;
        for (unsigned k = 0; k < r->n_ssids; k++) {
            const pk_ssid_t *s = &r->ssids[k];
            if (!lone_name(e, r, s)) {
                continue;
            }
            any = true;
            bool counted = false;
            for (unsigned j = 0; j < i && !counted; j++) {
                const pk_responder_t *o = &e->responders[j];
                if (!is_lone(o) || o->channel != channel) {
                    continue;
                }
                for (unsigned m = 0; m < o->n_ssids; m++) {
                    if (name_eq(&o->ssids[m], s->name, s->len) &&
                        lone_name(e, o, &o->ssids[m])) {
                        counted = true;
                        break;
                    }
                }
            }
            if (!counted) {
                (*names)++;
            }
        }
        if (any) {
            radios++;
            if (!*loudest || r->rssi > (*loudest)->rssi) {
                *loudest = r;
            }
        }
    }
    return radios;
}

uint8_t pk_ceiling(const pk_context_t *ctx)
{
    const uint32_t dwell = clamp_u32(ctx ? ctx->dwell_permil : 1000, 1, 1000);
    const uint32_t yield = clamp_u32(ctx ? ctx->bus_yield_permil : 1000, 1, 1000);
    /* Same shape as the other engines: hopping cannot reach the alarm band,
     * because "it never beaconed that name" is exactly the claim a hopping
     * receiver is least entitled to make. */
    uint32_t c = 56u + (38u * dwell) / 1000u;
    uint32_t pen = (yield >= 900u) ? 0u : (900u - yield) / 40u;
    if (pen > 15u) pen = 15u;
    c = (c > pen) ? c - pen : 0u;
    return (uint8_t)clamp_u32(c, 45u, 94u);
}

void pk_window_answer(pk_window_t *w, uint8_t channel, uint64_t t_us)
{
    if (!w) return;
    if (!w->start_us) {
        w->start_us = t_us ? t_us : 1u;
    }
    w->last_answer_us = t_us;
    if (channel) {
        w->answer_channel = channel;
    }
}

bool pk_window_live(const pk_window_t *w, uint64_t now_us)
{
    return w && w->last_answer_us && now_us >= w->last_answer_us &&
           now_us - w->last_answer_us <= PK_WINDOW_LIVE_US;
}

bool pk_window_due(const pk_window_t *w, uint64_t now_us, bool finding)
{
    if (!w || !w->start_us || now_us < w->start_us) {
        return false;
    }
    const uint64_t age = now_us - w->start_us;
    if (age >= PK_WINDOW_MAX_US) {
        return true;
    }
    if (finding) {
        if (pk_window_live(w, now_us)) {
            return false; /* the case is still being made */
        }
        /* Its suspect has gone quiet: over, whatever the window's age. */
        if (w->last_answer_us && now_us >= w->last_answer_us &&
            now_us - w->last_answer_us >= PK_WINDOW_OVER_US) {
            return true;
        }
    }
    return age >= PK_WINDOW_US;
}

void pk_window_roll(pk_window_t *w, uint64_t now_us)
{
    if (!w) return;
    const uint64_t keep = w->last_answer_us;
    const uint8_t ch = w->answer_channel;
    memset(w, 0, sizeof(*w));
    w->start_us = now_us ? now_us : 1u;
    w->last_answer_us = keep;
    w->answer_channel = ch;
}

static pk_band_t band_of(uint8_t score)
{
    if (score >= 70) return PK_BAND_KARMA_LIKELY;
    if (score >= 45) return PK_BAND_SUSPICIOUS;
    if (score >= 20) return PK_BAND_MIXED;
    return PK_BAND_NORMAL;
}

void pk_evaluate(const pk_engine_t *e, const pk_context_t *ctx, pk_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    if (!e || !ctx) {
        return;
    }

    out->ceiling = pk_ceiling(ctx);
    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    if (dwell < 500) {
        out->notes |= PK_NOTE_THIN_DWELL;
    }
    if (e->probes_seen == 0) {
        out->notes |= PK_NOTE_NO_PROBES;
    }

    /* Grade each responder; keep the worst. */
    uint32_t best_score = 0;
    for (unsigned i = 0; i < e->n_responders; i++) {
        const pk_responder_t *r = &e->responders[i];
        if (!r->in_use) {
            continue;
        }

        /* An address that has beaconed several different names is not
         * announcing networks, it is wearing them: see PK_PARADE_NAMES. */
        const unsigned shown = names_beaconed(r);
        const bool parade = shown >= PK_PARADE_NAMES;

        unsigned answered = 0, unannounced = 0, echoed = 0, impostor = 0;
        const pk_ssid_t *impostor_of = NULL;
        for (unsigned k = 0; k < r->n_ssids; k++) {
            const pk_ssid_t *s = &r->ssids[k];
            if (!s->answered) {
                continue;
            }
            answered++;
            if (!s->beaconed || parade) {
                unannounced++;
                if (s->echoed) {
                    echoed++;
                }
                /* Answering for a name somebody else is announcing. */
                if (beaconed_elsewhere(e, r, s)) {
                    impostor++;
                    if (!impostor_of) {
                        impostor_of = s;
                    }
                }
            }
        }
        if (answered == 0) {
            continue;
        }

        /* THE HIDDEN HALF OF A NETWORK: see PK_NOTE_HIDDEN. One name from a
         * radio whose beacons withhold theirs is that network's name, and
         * neither not announcing it nor answering when asked is evidence. */
        const bool hidden_net = r->hidden_beacons > 0u && unannounced == 1u && !parade;
        if (hidden_net) {
            echoed = 0;
        }

        /* --- BREADTH: how many names does one radio answer for? --------
         * Counted over the *unannounced* ones only. A corporate AP carrying
         * four announced SSIDs scores nothing here, which is the point. */
        /* For an address parading names the breadth is every name it wore,
         * heard answering for each or not: the count is the evidence. */
        const unsigned wide = (parade && shown > unannounced) ? shown : unannounced;
        uint32_t breadth = 0;
        if (wide >= 3) {
            breadth = 16 + (wide - 3) * 6;
        } else if (wide == 2) {
            breadth = 8;
        }
        if (r->overflow) {
            breadth += 8; /* it ran us out of slots, which is itself a signal */
        }
        breadth = clamp_u32(breadth, 0, 40);

        /* --- ABSENCE: the defining trait, scaled by how much we heard ----
         * The claim "it never announced this name" is only as strong as our
         * chance of having heard the announcement. Camped, that is a real
         * observation; hopping, it is mostly an admission of not listening. */
        uint32_t absence = 0;
        if (unannounced > 0 && !hidden_net) {
            const uint32_t share = (unannounced * 1000u) / answered;
            absence = (share * 30u) / 1000u;              /* 0..30 by ratio  */
            absence = (absence * dwell) / 1000u;          /* scaled by dwell */
        }
        absence = clamp_u32(absence, 0, 30);

        /* --- ECHO: answers that arrive right after somebody asked -------- */
        uint32_t echo = 0;
        if (echoed >= 1) {
            echo = 12 + (echoed - 1) * 9;
        }
        echo = clamp_u32(echo, 0, 30);

        /* --- IMPOSTOR: it answered for a name somebody else announces ---
         * Weighted above ECHO because it is not an absence: both halves were
         * heard. One is worth an alarm's worth of evidence on its own. */
        uint32_t imp = 0;
        if (impostor >= 1) {
            imp = 26 + (impostor - 1) * 10;
        }
        imp = clamp_u32(imp, 0, 40);

        uint32_t raw = breadth + absence + echo + imp;
        raw = clamp_u32(raw, 0, 100);
        uint32_t score = raw;

        uint8_t families = 0;
        if (breadth >= 12) families |= PK_FAM_BREADTH;
        if (absence >= 10) families |= PK_FAM_ABSENCE;
        if (echo >= 12) families |= PK_FAM_ECHO;
        if (imp >= 20) families |= PK_FAM_IMPOSTOR;

        unsigned family_count = 0;
        for (unsigned b = 0; b < 4; b++) {
            if (families & (1u << b)) family_count++;
        }

        /* A CONTRADICTION IS NOT WEAKENED BY HAVING BEEN ELSEWHERE.
         *
         * The ordinary ceiling exists because "it never beaconed that name"
         * is the claim a hopping receiver is least entitled to make. This
         * family makes no such claim - it heard the real access point say the
         * name and heard this one answer for it - so it is allowed past the
         * hopping ceiling, exactly as a sequence-order violation is in
         * pharos_watch.c. Still short of certainty, and never 100. */
        uint8_t ceiling = out->ceiling;
        if ((families & PK_FAM_IMPOSTOR) && ceiling < PK_CEILING_CONTRADICTION) {
            ceiling = PK_CEILING_CONTRADICTION;
        }

        /* An alarm requires the ABSENCE family specifically. Answering for
         * several networks is what a multi-SSID access point does all day;
         * it only becomes impersonation when the radio will not say those
         * names unless asked. */
        /* The alarm still requires that the radio would not say the name
         * unless asked - but IMPOSTOR is the stronger form of exactly that
         * claim, so it satisfies the requirement in ABSENCE's place. */
        /* A radio whose beacons were never decoded cannot be said to
         * announce nothing: a mesh satellite at the fringe is heard
         * answering (probe responses arrive) and never announcing (its
         * beacons do not resolve), and read KARMA LIKELY for two home
         * names. Only answering for names NOBODY here announces, several
         * of them, is the attack's own signature; the home's own names
         * are what a satellite answers for too. */
        if (r->beacons == 0u && (unannounced - impostor) < 3u) {
            out->notes |= PK_NOTE_UNHEARD;
            if (score > 44) {
                score = 44;
            }
        }
        /* An address heard beaconing several names stands in ABSENCE's
         * place the same way: it is not a claim about what was never said,
         * it is several things that were, so a receiver that was mostly
         * elsewhere may still make it. The hopping ceiling is not lifted. */
        if (!(families & (PK_FAM_ABSENCE | PK_FAM_IMPOSTOR)) && !parade && score > 44) {
            score = 44;
        }
        if (family_count < 2 && score > 44) {
            score = 44;
        }
        if (score > ceiling) {
            score = ceiling;
        }

        if (score >= best_score) {
            best_score = score;
            /* The winning responder's ceiling is the verdict's ceiling: a
             * contradiction lifts it, and the lift has to survive out of this
             * loop or the screen shows a bound the score already passed. */
            out->ceiling = ceiling;
            out->impostor_ssids = (uint8_t)impostor;
            out->impostor_name[0] = '\0';
            if (impostor_of) {
                const uint8_t n = impostor_of->len < PK_SSID_MAX
                                      ? impostor_of->len : PK_SSID_MAX;
                memcpy(out->impostor_name, impostor_of->name, n);
                out->impostor_name[n] = '\0';
            }
            out->score = (uint8_t)score;
            out->raw_score = (uint8_t)raw;
            out->families = families;
            out->c_breadth = (uint8_t)breadth;
            out->c_absence = (uint8_t)absence;
            out->c_echo = (uint8_t)echo;
            out->answered_ssids = (uint8_t)answered;
            out->unannounced = (uint8_t)unannounced;
            out->echoed = (uint8_t)echoed;
            /* About THIS suspect, so cleared when another takes its place. */
            out->paraded = parade ? (uint8_t)shown : 0u;
            out->notes &= (uint8_t)~(PK_NOTE_PARADE | PK_NOTE_HIDDEN);
            if (parade) {
                out->notes |= PK_NOTE_PARADE;
            }
            if (hidden_net) {
                out->notes |= PK_NOTE_HIDDEN;
            }
            memcpy(out->suspect, r->bssid, 6);
            if (r->overflow) {
                out->notes |= PK_NOTE_TABLE_FULL;
            }
            if (r->bssid[0] & 0x02) {
                out->notes |= PK_NOTE_LOCAL_MAC;
            }
            if (unannounced == 0 && answered >= 2) {
                out->notes |= PK_NOTE_MULTI_SSID;
            }
        }
    }

    /* --- ONE ADDRESS FOR EVERY NAME: see PK_LONE_RADIOS -----------------
     *
     * Judged as the one radio it most likely is: the same three families,
     * the same caps, the ordinary ceiling. Channel by channel, because one
     * transmitter is on one channel, and because standing on a channel
     * earns the claim "never announced" for that channel only. */
    for (unsigned i = 0; i < e->n_responders; i++) {
        const pk_responder_t *first = &e->responders[i];
        if (!is_lone(first)) {
            continue;
        }
        unsigned names = 0;
        const pk_responder_t *loudest = NULL;
        const unsigned radios = lone_on_channel(e, first->channel, &names, &loudest);
        if (radios < PK_LONE_RADIOS || names < PK_LONE_RADIOS || !loudest) {
            continue;
        }
        const uint32_t breadth = clamp_u32(16u + (names - 3u) * 6u, 0, 40);
        const uint32_t absence = (30u * dwell) / 1000u;
        const uint32_t echo = clamp_u32(12u + (names - 1u) * 9u, 0, 30);
        const uint32_t raw = clamp_u32(breadth + absence + echo, 0, 100);
        uint32_t score = raw;
        uint8_t families = PK_FAM_BREADTH | PK_FAM_ECHO;
        if (absence >= 10) {
            families |= PK_FAM_ABSENCE;
        } else if (score > 44) {
            score = 44; /* heard in passing: a reason to stay, not a finding */
        }
        const uint8_t ceiling = pk_ceiling(ctx);
        if (score > ceiling) {
            score = ceiling;
        }
        if (score <= best_score) {
            continue;
        }
        best_score = score;
        const unsigned shown_names = names > 255u ? 255u : names;
        out->ceiling = ceiling;
        out->score = (uint8_t)score;
        out->raw_score = (uint8_t)raw;
        out->families = families;
        out->c_breadth = (uint8_t)breadth;
        out->c_absence = (uint8_t)absence;
        out->c_echo = (uint8_t)echo;
        out->impostor_ssids = 0;
        out->impostor_name[0] = '\0';
        out->answered_ssids = (uint8_t)shown_names;
        out->unannounced = (uint8_t)shown_names;
        out->echoed = (uint8_t)shown_names;
        out->paraded = 0;
        out->lone_radios = (uint8_t)radios;
        out->notes &= (uint8_t)~(PK_NOTE_PARADE | PK_NOTE_HIDDEN | PK_NOTE_MULTI_SSID);
        memcpy(out->suspect, loudest->bssid, 6);
    }

    out->band = band_of(out->score);

    if (out->lone_radios) {
        out->headline = (out->band >= PK_BAND_SUSPICIOUS)
                            ? "Several radios, each answering to a name nobody announces"
                            : "Several radios answered for names nobody here announces";
        return;
    }

    switch (out->band) {
    case PK_BAND_KARMA_LIKELY:
        out->headline = (out->notes & PK_NOTE_PARADE)
                            ? "One address is announcing and answering to many names"
                            : "One radio answers to names it never announces";
        break;
    case PK_BAND_SUSPICIOUS:
        out->headline = (out->notes & PK_NOTE_PARADE)
                            ? "One address is announcing several different networks"
                            : "A radio is answering for networks it does not advertise";
        break;
    case PK_BAND_MIXED:
        out->headline = (out->notes & PK_NOTE_MULTI_SSID)
                            ? "Several networks here, all properly announced"
                        : ((out->notes & PK_NOTE_HIDDEN) && out->impostor_ssids)
                            ? "A nameless radio answers for a name another one announces"
                            : "Nothing yet that looks like impersonation";
        break;
    case PK_BAND_NORMAL:
    default:
        out->headline = (out->notes & PK_NOTE_NO_PROBES)
                            ? "No probe requests heard yet: nothing to answer"
                            : "Access points answer only for what they announce";
        break;
    }
}

const char *pk_band_name(pk_band_t band)
{
    switch (band) {
    case PK_BAND_NORMAL:       return "NORMAL";
    case PK_BAND_MIXED:        return "MIXED";
    case PK_BAND_SUSPICIOUS:   return "SUSPICIOUS";
    case PK_BAND_KARMA_LIKELY: return "KARMA LIKELY";
    default:                   return "?";
    }
}

const char *pk_band_advice(pk_band_t band)
{
    switch (band) {
    case PK_BAND_NORMAL:
        return "Radios here answer only for networks they also announce. That "
               "is what an honest access point looks like.";
    case PK_BAND_MIXED:
        return "One radio carries several networks and announces all of them, "
               "normal for a corporate or guest deployment.";
    case PK_BAND_SUSPICIOUS:
        return "A radio answered for a network it has never announced. Camp on "
               "this channel to be sure the announcement was not simply missed.";
    case PK_BAND_KARMA_LIKELY:
        return "A radio is agreeing to be whatever passing devices ask for. Do "
               "not let clients associate; preserve the log and locate it.";
    default:
        return "";
    }
}

const char *pk_advice(const pk_verdict_t *v)
{
    if (!v) {
        return "";
    }
    if (v->lone_radios) {
        return "Several addresses each answered for a name that nothing here "
               "announces, right after it was asked for. A bait radio can use "
               "a new address for every name. Stay on this channel: real "
               "access points will be heard announcing themselves.";
    }
    if ((v->notes & PK_NOTE_HIDDEN) && v->impostor_ssids) {
        return "A radio that withholds its name answers for a network another "
               "radio here announces. That is most often the same network's "
               "other half with its name switched off.";
    }
    if (v->band == PK_BAND_SUSPICIOUS && (v->notes & PK_NOTE_PARADE)) {
        return "One address announced several different network names and "
               "answered for them. An access point gives each of its networks "
               "an address of its own. Camp on this channel to be sure.";
    }
    return pk_band_advice(v->band);
}
