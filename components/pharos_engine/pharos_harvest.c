#include "pharos_harvest.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

static bool mac_broadcast(const uint8_t *a)
{
    for (int i = 0; i < 6; i++) {
        if (a[i] != 0xFF) return false;
    }
    return true;
}

void ph_reset(ph_state_t *s)
{
    if (s) {
        memset(s, 0, sizeof(*s));
    }
}

static void heard_add(ph_state_t *s, const uint8_t mac[6]);
static bool heard_has(const ph_state_t *s, const uint8_t mac[6]);

/* ---- what is remembered per network: see PH_MAX_NETS ------------------- */

static const ph_net_t *net_find(const ph_net_t *tab, unsigned n, const uint8_t *bssid)
{
    for (unsigned i = 0; i < n; i++) {
        if (mac_eq(tab[i].bssid, bssid)) {
            return &tab[i];
        }
    }
    return NULL;
}

/* Note that `bssid` said it again at `t_us`. A full table gives up the
 * network heard longest ago: both tables are about what was said lately. */
static void net_note(ph_net_t *tab, unsigned *n, const uint8_t *bssid, uint64_t t_us)
{
    ph_net_t *oldest = NULL;
    for (unsigned i = 0; i < *n; i++) {
        if (mac_eq(tab[i].bssid, bssid)) {
            if (t_us > tab[i].us) {
                tab[i].us = t_us; /* never backwards: it is what ages it */
            }
            return;
        }
        if (!oldest || tab[i].us < oldest->us) {
            oldest = &tab[i];
        }
    }
    ph_net_t *e = (*n < PH_MAX_NETS) ? &tab[(*n)++] : oldest;
    memcpy(e->bssid, bssid, 6);
    e->us = t_us;
}

/* Is anything on the table about this network: a conversation, or a
 * disconnect it addressed to everybody? */
static bool net_in_play(const ph_state_t *s, const uint8_t *bssid)
{
    for (unsigned i = 0; i < s->n; i++) {
        if (s->pairs[i].in_use && mac_eq(s->pairs[i].bssid, bssid)) {
            return true;
        }
    }
    return net_find(s->all_off, s->all_off_n, bssid) != NULL;
}

/* WHAT A NETWORK SAID ABOUT ITSELF, kept through a crowd.
 *
 * These tables hold eight, and every network in range beacons ten times a
 * second: in a block of flats, or under a flood of made-up networks, a
 * table that gave up its oldest entry turned over many times between two
 * beacons of the one network the verdict is about. Then forged beacons in
 * a victim's name were the only word left about it (the discount, bought),
 * and a network that really requires protection lost the discount it is
 * owed.
 *
 * So a network there is something on the table about keeps its place, and
 * the crowd turns over among itself: a full table gives up the oldest entry
 * of a network nothing is known about, and only a network in play may take
 * the place of another that is. */
static void net_note_kept(const ph_state_t *s, ph_net_t *tab, unsigned *n,
                          const uint8_t *bssid, uint64_t t_us)
{
    ph_net_t *idle = NULL, *oldest = NULL;
    for (unsigned i = 0; i < *n; i++) {
        if (mac_eq(tab[i].bssid, bssid)) {
            if (t_us > tab[i].us) {
                tab[i].us = t_us;
            }
            return;
        }
        if (!oldest || tab[i].us < oldest->us) {
            oldest = &tab[i];
        }
        if ((!idle || tab[i].us < idle->us) && !net_in_play(s, tab[i].bssid)) {
            idle = &tab[i];
        }
    }
    ph_net_t *e;
    if (*n < PH_MAX_NETS) {
        e = &tab[(*n)++];
    } else if (idle) {
        e = idle;
    } else if (net_in_play(s, bssid)) {
        e = oldest;
    } else {
        return;
    }
    memcpy(e->bssid, bssid, 6);
    e->us = t_us;
}

/* DOES THIS NETWORK PROTECT ITS MANAGEMENT FRAMES? WHO SAYS SO?
 *
 * The discount for a protected network is large: forced evidence on it is
 * cut by a third and kept under the alarm, because a forged disconnect does
 * not work there. The engine used to learn it from any disconnect carrying
 * element 76. It cannot check that element - the check needs the network's
 * key - so sixteen bytes of anything on an attacker's own forged
 * disconnects marked the victim's network protected: 64 became 41, "looks
 * deliberate" became "normal traffic". The frames doing the damage vouched
 * for themselves.
 *
 * So the network has to say it too, in its beacons, which the attacker
 * does not send. Protected is: beacons that REQUIRE protection (then every
 * client has it, whatever a disconnect carries); or beacons that say the
 * network CAN, together with the element heard on a disconnect addressed
 * to everybody. And never where beacons heard for the same network
 * disagree - security described both with protection and without is
 * somebody lying about it, and the discount is not given on trust.
 *
 * What is left: an attacker who also forges the network's beacons, in its
 * name, with protection claimed, AND whose forgeries are the only beacons
 * heard. The real ones are ten a second. */
static bool net_protected(const ph_state_t *s, const uint8_t *bssid)
{
    if (net_find(s->mfp_not, s->mfp_not_n, bssid)) {
        return false;
    }
    if (net_find(s->mfp_req, s->mfp_req_n, bssid)) {
        return true;
    }
    return net_find(s->mfp_can, s->mfp_can_n, bssid) &&
           net_find(s->mfp, s->mfp_n, bssid);
}

/* A row that was not on the table when its network disconnected everybody
 * is armed from that disconnect now - if it was inside the window, and if
 * this row has not already been through it. One disconnect explains one
 * handshake per client, exactly as a directed one does. */
static void arm_from_all(const ph_state_t *s, ph_pair_t *p, uint64_t t_us)
{
    const ph_net_t *n = net_find(s->all_off, s->all_off_n, p->bssid);
    if (!n || t_us < n->us || (t_us - n->us) > PH_FORCE_WINDOW_US) {
        return;
    }
    if (p->deauths && p->last_deauth_us >= n->us) {
        return;
    }
    p->deauths++;
    p->last_deauth_us = n->us;
    p->deauth_armed = true;
    p->armed_by_all = true;
}

/* Entries older than `span_us` leave, and the rest close up. */
static void net_expire(ph_net_t *tab, unsigned *n, uint64_t now_us, uint64_t span_us)
{
    unsigned w = 0;
    for (unsigned i = 0; i < *n; i++) {
        if (now_us > tab[i].us && (now_us - tab[i].us) > span_us) {
            continue;
        }
        if (w != i) {
            tab[w] = tab[i];
        }
        w++;
    }
    *n = w;
}

/* Does this row hold anything a verdict or a lead is built from? */
static bool pair_has_evidence(const ph_pair_t *p)
{
    return p->forced || p->pmkid_orphan || p->m1_pending_pmkid || p->m1_unknown ||
           p->rejoin || p->approach == PH_APPROACH_WAITING ||
           p->approach == PH_APPROACH_UNUSED || p->approach == PH_APPROACH_UNKNOWN;
}

/* A FULL TABLE USED TO BE THE END OF LISTENING. Twenty-four conversations
 * is a few minutes of a busy room; kept all day, the table filled once and
 * every later client - the one being attacked included - was turned away.
 * The row that makes way is the one unheard for longest that carries no
 * evidence. A row heard within the force window is never taken: a
 * disconnect may be waiting there for its handshake. With nothing to give
 * up the table really is full, and the verdict says so. */
static ph_pair_t *pair_evict(ph_state_t *s, uint64_t t_us)
{
    ph_pair_t *old = NULL;
    for (unsigned i = 0; i < s->n; i++) {
        ph_pair_t *q = &s->pairs[i];
        if (!q->in_use || pair_has_evidence(q)) {
            continue;
        }
        if (t_us < q->last_us || (t_us - q->last_us) <= PH_FORCE_WINDOW_US) {
            continue;
        }
        if (!old || q->last_us < old->last_us) {
            old = q;
        }
    }
    return old;
}

static ph_pair_t *pair_get(ph_state_t *s, const uint8_t *bssid, const uint8_t *client,
                           const pharos_ev_dot11_t *f, uint64_t t_us)
{
    ph_pair_t *p = NULL;
    for (unsigned i = 0; i < s->n; i++) {
        if (s->pairs[i].in_use && mac_eq(s->pairs[i].bssid, bssid) &&
            mac_eq(s->pairs[i].client, client)) {
            p = &s->pairs[i];
            break;
        }
    }
    if (!p) {
        if (s->n < PH_MAX_PAIRS) {
            p = &s->pairs[s->n++];
        } else {
            p = pair_evict(s, t_us);
            if (!p) {
                s->full = true;
                return NULL;
            }
        }
        memset(p, 0, sizeof(*p));
        memcpy(p->bssid, bssid, 6);
        memcpy(p->client, client, 6);
        p->in_use = true;
        p->client_heard = heard_has(s, client);
    }
    p->last_us = t_us;
    /* Only a channel the radio can be sent to: this is what a lead asks to
     * camp on. */
    if (f->channel >= 1u && f->channel <= 14u) {
        p->channel = f->channel;
    }
    return p;
}

/* Was the receiver on this channel, taking data frames, from `from_us`
 * until now? See ph_hearing(): a hop or a change of lens is a new arrival,
 * so "since before the event" means "without a break since the event". */
static bool listening_from(const ph_state_t *s, uint8_t ch, uint64_t from_us)
{
    if (s->listen_ch == PH_HEAR_NOTHING) {
        return false;
    }
    if (s->listen_ch != PH_HEAR_EVERYTHING && (ch == 0u || s->listen_ch != ch)) {
        return false;
    }
    return s->listen_since_us <= from_us;
}

/* Is this conversation a join that keeps failing? See PH_FAILING_RUN. */
static bool pair_failing(const ph_pair_t *p, uint64_t t_us)
{
    return p->failing_us && t_us >= p->failing_us &&
           (t_us - p->failing_us) <= PH_FORCE_BURST_US;
}

/* Roll a this-period / last-period pair of counters forward to `t_us`. */
static void period_roll(uint64_t *start_us, uint64_t span_us, uint64_t t_us,
                        uint32_t *now_a, uint32_t *prev_a, uint32_t *now_b,
                        uint32_t *prev_b)
{
    if (*start_us == 0u || t_us < *start_us) {
        if (*start_us == 0u) {
            *start_us = t_us ? t_us : 1u;
        }
        return; /* a clock that went backwards rolls nothing */
    }
    if (t_us - *start_us < span_us) {
        return;
    }
    const bool skipped = (t_us - *start_us) >= 2u * span_us;
    *prev_a = skipped ? 0u : *now_a;
    *now_a = 0;
    if (now_b) {
        *prev_b = skipped ? 0u : *now_b;
        *now_b = 0;
    }
    *start_us = skipped ? t_us : *start_us + span_us;
}

static bool listening_on(const ph_state_t *s, uint8_t ch)
{
    return s->listen_ch == PH_HEAR_EVERYTHING ||
           (s->listen_ch != PH_HEAR_NOTHING && ch != 0u && s->listen_ch == ch);
}

void ph_hearing(ph_state_t *s, uint8_t channel, uint64_t since_us)
{
    if (!s) {
        return;
    }
    s->listen_ch = channel;
    s->listen_since_us = (channel == PH_HEAR_NOTHING) ? 0u : since_us;
}

void ph_turn_granted(ph_state_t *s, uint64_t now_us)
{
    if (!s) {
        return;
    }
    if (s->paid || s->ask_backoff_us == 0u) {
        s->ask_backoff_us = PH_ASK_MIN_US;
    } else {
        s->ask_backoff_us *= 2u;
        if (s->ask_backoff_us > PH_ASK_MAX_US) {
            s->ask_backoff_us = PH_ASK_MAX_US;
        }
    }
    s->paid = false;
    s->ask_next_us = now_us + s->ask_backoff_us;
}

/* BACK ON THE OTHER BOX.
 *
 * A disconnect arms one conversation: this client with this access point.
 * A home with a mesh, or a router and an extender, has two access points on
 * one network, and a client knocked off one very often comes back on the
 * other - into a conversation nothing armed. Six kicks in half a minute
 * against such a home, six handshakes taken, read "normal traffic, nothing
 * forcing them".
 *
 * So the arming follows the CLIENT: a row with no fresh disconnect of its
 * own takes one from the same client's row with another access point, and
 * that row gives it up - one disconnect still explains one handshake.
 *
 * Only a disconnect sent in the ACCESS POINT'S name. The client's own
 * goodbye, then a join next door, is a phone walking through the house. And
 * not one addressed to everybody: a mesh node restarting says that, and its
 * clients all move to the other node, and nobody did anything to them. An
 * attacker who disconnects everybody on one box of a two-box home and takes
 * the handshakes on the other is therefore still missed.
 *
 * It does not ask whether the two are one network. Knocked off by name and
 * shaking hands elsewhere inside three seconds is the same event whichever
 * it is, and a router that steers a client to its other box does it minutes
 * apart, which PH_FORCE_BURST_US already tells from this. */
static void arm_from_sibling(ph_state_t *s, ph_pair_t *p, uint64_t t_us)
{
    if (p->deauth_armed && t_us >= p->last_deauth_us &&
        (t_us - p->last_deauth_us) <= PH_FORCE_WINDOW_US) {
        return; /* it has its own */
    }
    for (unsigned i = 0; i < s->n; i++) {
        ph_pair_t *q = &s->pairs[i];
        if (q == p || !q->in_use || !q->deauth_armed || !q->armed_by_ap ||
            !mac_eq(q->client, p->client)) {
            continue;
        }
        if (t_us >= q->last_deauth_us &&
            (t_us - q->last_deauth_us) <= PH_FORCE_WINDOW_US) {
            p->deauth_armed = true;
            p->armed_by_all = false;
            p->armed_by_ap = true;
            p->last_deauth_us = q->last_deauth_us;
            q->deauth_armed = false;
            return;
        }
    }
}

/* THE KEY FITS.
 *
 * Two things only a client holding the right key does: its handshake goes
 * as far as message 3, and it sends protected data. A device with an old
 * password does neither, ever - which is the whole of what makes it a
 * failing join. So whatever was credited to this client up to now is of a
 * client that can join: it is `proven`, and three message 1s cannot take
 * it back. And a client seen holding the key is not, at this moment,
 * failing to join. See PH_FAILING_RUN. */
static void key_fits(ph_pair_t *p)
{
    p->proven = p->forced;
    p->failing_us = 0;
}

void ph_observe(ph_state_t *s, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    if (!s || !f) {
        return;
    }
    /* WHAT THE NETWORK SAYS ABOUT ITSELF, in its own beacons: that it can
     * protect management frames, that it requires it, or - security
     * described and neither bit set - that it does not. See net_protected(). */
    if (f->type == PHAROS_FT_MGMT &&
        (f->subtype == PHAROS_ST_BEACON || f->subtype == PHAROS_ST_PROBE_RESP) &&
        (f->rsn_flags & PHAROS_RSN_F_PRESENT)) {
        if (f->rsn_flags & PHAROS_RSN_F_MFP_REQUIRED) {
            net_note_kept(s, s->mfp_req, &s->mfp_req_n, f->a3, t_us);
        }
        if (f->rsn_flags & (PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_MFP_REQUIRED)) {
            net_note_kept(s, s->mfp_can, &s->mfp_can_n, f->a3, t_us);
        } else {
            net_note_kept(s, s->mfp_not, &s->mfp_not_n, f->a3, t_us);
        }
    }
    /* The element itself, on a disconnect addressed to a GROUP: the only
     * place the standard puts it. One addressed to a single client is
     * protected by encryption and carries no such element, so an element
     * there is somebody's decoration. */
    if ((f->flags & PHAROS_DOT11_F_MFP_SEEN) && (f->a1[0] & 1u)) {
        /* Of THIS network, and of no other: see PH_MAX_NETS. */
        net_note(s->mfp, &s->mfp_n, f->a3, t_us);
    }

    if (f->type == PHAROS_FT_MGMT &&
        (f->subtype == PHAROS_ST_DEAUTH || f->subtype == PHAROS_ST_DISASSOC)) {
        s->deauths++;
        /* A broadcast disconnect hits every client at once. It cannot be
         * attributed to one conversation, so it arms every one we know of -
         * which is exactly what it does on the air. */
        if (mac_broadcast(f->a1)) {
            for (unsigned i = 0; i < s->n; i++) {
                if (s->pairs[i].in_use && mac_eq(s->pairs[i].bssid, f->a3)) {
                    s->pairs[i].deauths++;
                    s->pairs[i].last_deauth_us = t_us;
                    s->pairs[i].deauth_armed = true;
                    s->pairs[i].armed_by_all = true;
                    s->pairs[i].armed_by_ap = false; /* see arm_from_sibling() */
                    s->pairs[i].m1_run = 0;
                    s->pairs[i].last_us = t_us;
                }
            }
            /* ...and the ones we do not know of yet, when they come back:
             * see arm_from_all(). A new disconnect is a new drop. */
            net_note(s->all_off, &s->all_off_n, f->a3, t_us);
            s->all_claimed = false;
            return;
        }
        /* Directed: the victim is whichever side is not the access point. */
        const uint8_t *client = mac_eq(f->a1, f->a3) ? f->a2 : f->a1;
        ph_pair_t *p = pair_get(s, f->a3, client, f, t_us);
        if (p) {
            p->deauths++;
            p->last_deauth_us = t_us;
            p->deauth_armed = true;
            p->armed_by_all = false;
            /* Said in the access point's name, or the client's own
             * goodbye? See arm_from_sibling(). */
            p->armed_by_ap = mac_eq(f->a2, f->a3);
            /* A disconnect ends a run of repeated message 1s: the next one
             * is a new attempt, not the access point retrying. */
            p->m1_run = 0;
        }
        return;
    }

    /* Any frame transmitted BY a radio proves we can hear it - which is what
     * licenses us to treat its silence as meaningful later. Recorded before
     * the EAPOL filter, because most of a client's traffic is not EAPOL.
     * Not for beacons and probe responses: the question is only ever asked
     * of CLIENTS, and in a dense flat thirty routers filled the table before
     * the first client spoke - after which no client's silence counted and
     * a PMKID harvest read SUSPECTED instead of LIKELY. */
    if (!(f->type == PHAROS_FT_MGMT &&
          (f->subtype == PHAROS_ST_BEACON || f->subtype == PHAROS_ST_PROBE_RESP))) {
        heard_add(s, f->a2);
    }

    /* THE APPROACH. An association request is a management frame: unencrypted,
     * always delivered, and impossible for a PMKID attack to skip. */
    if (f->type == PHAROS_FT_MGMT &&
        (f->subtype == PHAROS_ST_ASSOC_REQ || f->subtype == PHAROS_ST_REASSOC_REQ)) {
        ph_pair_t *ap = pair_get(s, f->a1, f->a2, f, t_us); /* a1 = AP, a2 = client */
        if (ap) {
            ap->assoc_req++;
            ap->assoc_us = t_us;
            /* Whether anything comes of it is decided in ph_settle(), by a
             * receiver that either stayed to listen or did not. */
            ap->approach = PH_APPROACH_WAITING;
            arm_from_all(s, ap, t_us);
            arm_from_sibling(s, ap, t_us);
            /* Knocked off and straight back: the half of a forced capture a
             * receiver without data frames can see. Not consumed - the
             * handshake, if it is heard, still claims the disconnect. */
            if (ap->deauth_armed && t_us >= ap->last_deauth_us &&
                (t_us - ap->last_deauth_us) <= PH_FORCE_WINDOW_US &&
                !pair_failing(ap, t_us)) {
                ap->rejoin++;
                ap->last_rejoin_us = t_us;
            }
        }
        return;
    }

    /* Data FROM a client that has associated is the network being used, which
     * is exactly what a harvester never does. */
    if (f->type == PHAROS_FT_DATA) {
        /* TO THE NETWORK IT JOINED, not merely from that address: one radio
         * that approached three networks and used one of them has used one.
         * The first row with the client's address used to take the credit
         * and the loop stopped there, whichever network the frame was for.
         * A frame heard late still counts - "never used it" is withdrawn by
         * the first frame that shows it did. */
        for (unsigned i = 0; i < s->n; i++) {
            ph_pair_t *q = &s->pairs[i];
            if (q->in_use && q->approach != PH_APPROACH_NONE &&
                mac_eq(q->client, f->a2) &&
                (mac_eq(q->bssid, f->a1) || mac_eq(q->bssid, f->a3))) {
                q->approach = PH_APPROACH_USED;
                q->last_us = t_us;
            }
            /* Protected, so sent with the key. Not asked of a frame that
             * needs none: a client failing to join chatters too. */
            if (q->in_use && (f->flags & PHAROS_DOT11_F_PROTECTED) &&
                mac_eq(q->client, f->a2) &&
                (mac_eq(q->bssid, f->a1) || mac_eq(q->bssid, f->a3))) {
                key_fits(q);
            }
        }
    }

    if (f->type != PHAROS_FT_DATA || f->eapol == 0) {
        return;
    }

    /* Messages 1 and 3 travel from the access point; 2 and 4 from the client.
     * That is how the pair is identified without needing to know either role
     * in advance. */
    const bool from_ap = (f->eapol == 1 || f->eapol == 3);
    const uint8_t *bssid = from_ap ? f->a2 : f->a1;
    const uint8_t *client = from_ap ? f->a1 : f->a2;
    ph_pair_t *p = pair_get(s, bssid, client, f, t_us);
    if (!p) {
        return;
    }

    if (f->eapol == 1) {
        arm_from_all(s, p, t_us);
        arm_from_sibling(s, p, t_us);
        /* The access point repeating itself? Counted before this message 1
         * replaces the time of the last. */
        const bool repeat = p->m1 && t_us >= p->last_m1_us &&
                            (t_us - p->last_m1_us) <= PH_M1_RETRY_US;
        /* ...and not the RADIO repeating itself. A frame that was not
         * acknowledged is sent again within milliseconds, marked as a
         * resend: that is one message 1 heard twice, and beside somebody
         * flooding disconnects acknowledgements are exactly what is lost.
         * The access point's own retry is a new frame and is not marked. */
        const bool resend = repeat && (f->flags & PHAROS_DOT11_F_RETRY) && p->m1_run;
        if (!resend) {
            p->m1_run = (uint8_t)(repeat ? (p->m1_run < 255u ? p->m1_run + 1u : 255u) : 1u);
        }
        p->m1++;
        s->handshakes++; /* into the current period: ph_settle() rolls them */
        if (t_us > s->last_hs_us) {
            s->last_hs_us = t_us; /* never backwards: it is what ages the counts */
        }
        s->m1_total++;
        if (f->flags & PHAROS_DOT11_F_PMKID) {
            s->m1_pmkid++;
        }
        p->last_m1_us = t_us;
        if (f->flags & PHAROS_DOT11_F_PMKID) {
            p->pmkid_req++;
            /* Held open until a message 2 answers it, or the sweep settles.
             * An unanswered PMKID request is the clientless attack; a normal
             * client always follows through. */
            p->m1_pending_pmkid = true;
        }
        /* Did a disconnect just precede this handshake? That ordering, tightly
         * spaced, is the forced cycle. */
        if (p->deauth_armed && t_us >= p->last_deauth_us &&
            (t_us - p->last_deauth_us) <= PH_FORCE_WINDOW_US &&
            !pair_failing(p, t_us)) {
            /* Inside a burst it accumulates; minutes after the last one it
             * starts over. See PH_FORCE_BURST_US. */
            if (p->forced && t_us > p->last_forced_us &&
                t_us - p->last_forced_us > PH_FORCE_BURST_US) {
                p->forced = 0;
                p->forced_shared = 0;
                p->proven = 0;
            }
            p->forced++;
            /* Not the first back after a disconnect addressed to everybody:
             * counted, and sharing that one drop. See PH_MAX_NETS. */
            if (p->armed_by_all) {
                if (s->all_claimed) {
                    p->forced_shared++;
                }
                s->all_claimed = true;
            }
            p->last_forced_us = t_us;
            s->paid = true;
            /* Consume it: one disconnect explains one handshake, not a run. */
            p->deauth_armed = false;
        }
        /* THE KEY DOES NOT FIT. The access point has now said message 1
         * PH_FAILING_RUN times running to a client that keeps answering
         * wrongly or not at all. Whatever disconnects surround this, they
         * are the access point giving up on a join, not somebody collecting
         * a handshake - and what was credited before the repeats showed it
         * is taken back. */
        /* BUT NOT WHAT WAS PROVEN. Message 1 carries no proof of who sent
         * it: anybody can send three in the access point's name, three
         * seconds apart, and nine captures heard in full became none - 70
         * to 32 - with the next minute of them free as well. Cycles of a
         * client since seen to hold the key stand (see key_fits()); the
         * ones nothing vouches for are what a failing join explains. */
        if (p->m1_run >= PH_FAILING_RUN) {
            p->failing_us = t_us;
            if (p->forced > p->proven) {
                p->forced = p->proven;
            }
            if (p->forced_shared > p->forced) {
                p->forced_shared = p->forced;
            }
            if (!p->proven) {
                p->rejoin = 0;
            }
        }
    } else if (f->eapol == 2) {
        p->m2++;
        heard_add(s, f->a2); /* message 2 is itself proof we can hear them */
        if (p->m1_pending_pmkid) {
            p->m1_pending_pmkid = false; /* completed: an ordinary client */
        }
    } else {
        /* Message 3 or 4: the handshake is going through, so the message 1
         * before it was not a retry of anything. */
        p->m1_run = 0;
        key_fits(p);
    }
}

static void heard_add(ph_state_t *s, const uint8_t mac[6])
{
    /* On every conversation this radio is the client of, where the table
     * below cannot lose it: see ph_pair_t.client_heard. */
    for (unsigned i = 0; i < s->n; i++) {
        if (s->pairs[i].in_use && mac_eq(s->pairs[i].client, mac)) {
            s->pairs[i].client_heard = true;
        }
    }
    for (unsigned i = 0; i < s->heard_n; i++) {
        if (memcmp(s->heard[i], mac, 6) == 0) {
            return;
        }
    }
    if (s->heard_n < PH_MAX_HEARD) {
        memcpy(s->heard[s->heard_n++], mac, 6);
    } else {
        /* Full: the newest radio replaces the oldest slot rather than
         * being forgotten, so a long session keeps hearing new clients. */
        memcpy(s->heard[s->heard_next], mac, 6);
        s->heard_next = (uint8_t)((s->heard_next + 1u) % PH_MAX_HEARD);
    }
}

static bool heard_has(const ph_state_t *s, const uint8_t mac[6])
{
    for (unsigned i = 0; i < s->heard_n; i++) {
        if (memcmp(s->heard[i], mac, 6) == 0) {
            return true;
        }
    }
    return false;
}

static bool older_than(uint64_t now_us, uint64_t t_us, uint64_t span_us)
{
    return now_us > t_us && (now_us - t_us) > span_us;
}

void ph_settle(ph_state_t *s, uint64_t now_us)
{
    if (!s) {
        return;
    }
    for (unsigned i = 0; i < s->n; i++) {
        ph_pair_t *q = &s->pairs[i];
        if (!q->in_use) {
            continue;
        }

        /* THE APPROACH: DID ANYTHING COME OF IT, AND WERE WE THERE TO SEE?
         *
         * "Joined and never used it" is a claim about two seconds of
         * silence, and a receiver that left the channel during them has not
         * heard silence - it has heard nothing. That outcome is UNKNOWN, and
         * it stays unknown: coming back later and finding the client quiet
         * proves only that an idle phone is idle. */
        if (q->approach == PH_APPROACH_WAITING) {
            if (!listening_from(s, q->channel, q->assoc_us)) {
                q->approach = PH_APPROACH_UNKNOWN;
            } else if (now_us >= q->assoc_us &&
                       (now_us - q->assoc_us) >= PH_USE_LISTEN_US) {
                q->approach = PH_APPROACH_UNUSED;
                s->paid = true;
            }
        }

        if (q->m1_pending_pmkid) {
            /* THE SAME RULE FOR THE MESSAGE 2 THAT NEVER CAME. The receiver
             * has to have stayed for the whole grace period, or the answer
             * was simply sent to an empty room. */
            if (!listening_from(s, q->channel, q->last_m1_us)) {
                q->m1_pending_pmkid = false;
                q->m1_unknown = true;
                q->m1_unknown_us = q->last_m1_us;
            } else if (now_us >= q->last_m1_us &&
                       (now_us - q->last_m1_us) >= PH_PMKID_GRACE_US) {
                /* TOO SOON TO CALL IT UNANSWERED, until now.
                 *
                 * The lens settles on every tick - twenty times a second -
                 * and this once retired the latch on the first one, so a
                 * message 2 arriving twenty milliseconds later found nothing
                 * left to complete. An ordinary roam on an ordinary WPA2
                 * network was billed as a PMKID orphan. A solicitation is
                 * only unanswered once a client has had time to answer. */
                q->m1_pending_pmkid = false;
                /* Never heard this client transmit at all? Then we have no
                 * standing to call its message 2 missing - see `heard`. Read
                 * from the row: the table may have turned over twice in the
                 * two seconds this waited. */
                if (q->client_heard) {
                    q->pmkid_orphan++;
                    q->last_orphan_us = q->last_m1_us;
                    s->paid = true;
                }
            }
        }

        /* ---- nothing is kept for ever --------------------------------- */
        if (q->forced && older_than(now_us, q->last_forced_us, PH_EVIDENCE_US)) {
            q->forced = 0;
            q->forced_shared = 0;
            q->proven = 0;
        }
        if (q->pmkid_orphan && older_than(now_us, q->last_orphan_us, PH_EVIDENCE_US)) {
            q->pmkid_orphan = 0;
        }
        if (q->m1_unknown && older_than(now_us, q->m1_unknown_us, PH_LEAD_US)) {
            q->m1_unknown = false;
        }
        if (q->rejoin && older_than(now_us, q->last_rejoin_us, PH_EVIDENCE_US)) {
            q->rejoin = 0;
        }
        if (q->approach != PH_APPROACH_NONE && q->approach != PH_APPROACH_WAITING &&
            older_than(now_us, q->assoc_us, PH_EVIDENCE_US)) {
            q->approach = PH_APPROACH_NONE;
            q->assoc_req = 0;
        }
        if (older_than(now_us, q->last_us, PH_PAIR_STALE_US) && !q->m1_pending_pmkid &&
            q->approach != PH_APPROACH_WAITING) {
            q->in_use = false;
        }
    }

    /* Close the gaps the rows that left have made: everything else here
     * walks 0..n and a table that only ever grew was full within minutes. */
    unsigned w = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (!s->pairs[i].in_use) {
            continue;
        }
        if (w != i) {
            s->pairs[w] = s->pairs[i];
        }
        w++;
    }
    if (w < s->n) {
        memset(&s->pairs[w], 0, (size_t)(s->n - w) * sizeof(s->pairs[0]));
        s->n = w;
        s->full = false;
    }

    /* Two minutes after the last handshake none of them is "lately"; and
     * while they keep coming, each is still only counted for a period or
     * two. Without the second half, one handshake a minute kept every
     * handshake since morning on the count. */
    if (older_than(now_us, s->last_hs_us, PH_EVIDENCE_US)) {
        s->handshakes = 0;
        s->handshakes_prev = 0;
        s->hs_period_us = 0;
    } else {
        period_roll(&s->hs_period_us, PH_EVIDENCE_US, now_us, &s->handshakes,
                    &s->handshakes_prev, NULL, NULL);
    }
    if (older_than(now_us, s->last_hs_us, PH_SAMPLE_US)) {
        s->m1_total = s->m1_total_prev = 0;
        s->m1_pmkid = s->m1_pmkid_prev = 0;
        s->sample_period_us = 0;
    } else {
        period_roll(&s->sample_period_us, PH_SAMPLE_US, now_us, &s->m1_total,
                    &s->m1_total_prev, &s->m1_pmkid, &s->m1_pmkid_prev);
    }
    /* A network's protection is believed for as long as the PMKID sample
     * is. (The other table needs no ageing here: a disconnect addressed to
     * everybody is only ever consulted inside PH_FORCE_WINDOW_US of its
     * own stamp, by the frame that asks.) */
    net_expire(s->mfp, &s->mfp_n, now_us, PH_SAMPLE_US);
    net_expire(s->mfp_can, &s->mfp_can_n, now_us, PH_SAMPLE_US);
    net_expire(s->mfp_req, &s->mfp_req_n, now_us, PH_SAMPLE_US);
    net_expire(s->mfp_not, &s->mfp_not_n, now_us, PH_SAMPLE_US);
}

uint8_t ph_ceiling(const ph_context_t *ctx)
{
    if (!ctx) {
        return 58;
    }
    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    uint32_t c = 58u + (38u * dwell) / 1000u;

    /* A handshake is two frames, seconds apart at most. Losing frames to a
     * full ring costs this engine more than it costs a rate-based one, because
     * the evidence is an ORDERING and a gap breaks it. */
    const uint32_t yield = clamp_u32(ctx->yield_permil ? ctx->yield_permil : 1000, 1, 1000);
    if (yield < 900) {
        c -= clamp_u32((900u - yield) / 40u, 0, 14);
    }
    return (uint8_t)clamp_u32(c, 40u, 96u);
}

static ph_band_t band_of(uint8_t score)
{
    if (score >= 70) return PH_BAND_HARVEST_LIKELY;
    if (score >= 45) return PH_BAND_SUSPECTED;
    if (score >= 20) return PH_BAND_HANDSHAKES;
    return PH_BAND_QUIET;
}

/* The newest thing that scored, and where: what "still going on" and "which
 * channel to stand on" are read from. */
static void evidence_note(ph_verdict_t *out, uint64_t t_us, uint8_t channel)
{
    if (t_us >= out->evidence_us) {
        out->evidence_us = t_us;
        out->evidence_channel = channel;
    }
}

static bool lead_fresh(uint64_t now_us, uint64_t t_us)
{
    return now_us == 0u || now_us < t_us || (now_us - t_us) <= PH_LEAD_US;
}

/* WHAT WAS OVERHEARD THAT ONLY STANDING STILL CAN JUDGE.
 *
 * One phone joining a network while the receiver is elsewhere is every
 * minute of every day, and asking for the radio each time would take it
 * from the watches that are using it. A lead is the unknown outcome that
 * already has the collector's shape:
 *
 *   - one radio that approached two networks or more, with what it did on
 *     at least one of them unheard. A client joins the network it belongs
 *     to; it does not shop;
 *   - three approaches on one channel, inside half a minute, with nobody
 *     listening for what followed any of them;
 *   - two PMKID requests whose answers nobody was listening for;
 *   - two clients (or one, twice) knocked off and asking straight back in,
 *     with no handshake heard - which is what a forced capture looks like
 *     to a receiver that is not being given data frames.
 *
 * Returns the channel to camp on, 0 for none. */
static uint8_t lead_channel(const ph_state_t *s, uint64_t now_us)
{
    uint8_t ch_unknown[15];
    memset(ch_unknown, 0, sizeof(ch_unknown));
    unsigned m1_unknown = 0, rejoins = 0;
    uint8_t m1_ch = 0, rejoin_ch = 0, shop_ch = 0;
    uint64_t m1_us = 0, rejoin_us = 0;

    for (unsigned i = 0; i < s->n; i++) {
        const ph_pair_t *p = &s->pairs[i];
        if (!p->in_use) {
            continue;
        }
        const bool unknown = (p->approach == PH_APPROACH_UNKNOWN) &&
                             lead_fresh(now_us, p->assoc_us);
        if (unknown) {
            if (p->channel < 15u && ch_unknown[p->channel] < 255u) {
                ch_unknown[p->channel]++;
            }
            /* Did this same radio approach another network as well? */
            for (unsigned k = 0; k < s->n && !shop_ch; k++) {
                const ph_pair_t *q = &s->pairs[k];
                if (k != i && q->in_use && q->assoc_req && mac_eq(q->client, p->client)) {
                    shop_ch = p->channel;
                }
            }
        }
        if (p->m1_unknown && lead_fresh(now_us, p->m1_unknown_us)) {
            m1_unknown++;
            if (p->m1_unknown_us >= m1_us) {
                m1_us = p->m1_unknown_us;
                m1_ch = p->channel;
            }
        }
        if (p->rejoin && !p->forced && lead_fresh(now_us, p->last_rejoin_us)) {
            rejoins += p->rejoin;
            if (p->last_rejoin_us >= rejoin_us) {
                rejoin_us = p->last_rejoin_us;
                rejoin_ch = p->channel;
            }
        }
    }
    if (shop_ch) {
        return shop_ch;
    }
    if (m1_unknown >= 2u && m1_ch) {
        return m1_ch;
    }
    if (rejoins >= 2u && rejoin_ch) {
        return rejoin_ch;
    }
    for (uint8_t c = 1; c < 15u; c++) {
        if (ch_unknown[c] >= 3u) {
            return c;
        }
    }
    return 0;
}

static unsigned popcount8(uint8_t v)
{
    unsigned n = 0;
    while (v) { n += (v & 1u); v >>= 1; }
    return n;
}

void ph_evaluate(const ph_state_t *s, const ph_context_t *ctx, ph_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    if (!s || !ctx) {
        return;
    }
    out->ceiling = ph_ceiling(ctx);
    out->handshakes = s->handshakes + s->handshakes_prev;
    out->m1_seen = s->m1_total + s->m1_total_prev;
    out->m1_with_pmkid = s->m1_pmkid + s->m1_pmkid_prev;

    /* Enough message 1s have gone by with no PMKID in any of them for the
     * absence to be a finding rather than a gap in the record. */
    if (out->m1_seen >= PH_PMKID_SAMPLE && out->m1_with_pmkid == 0u) {
        out->notes |= PH_NOTE_NO_PMKID;
    }

    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    if (dwell < 500) {
        out->notes |= PH_NOTE_THIN_SWEEP;
    }
    if (ctx->yield_permil && ctx->yield_permil < 900) {
        out->notes |= PH_NOTE_DROPS;
    }
    if (s->full) {
        out->notes |= PH_NOTE_FULL;
    }
    if (out->handshakes) {
        /* Say plainly which half of the handshake is even visible. */
        out->notes |= PH_NOTE_PROTECTED;
    }
    if (ctx->mfp_required) {
        out->notes |= PH_NOTE_MFP;
    }

    /* Forced cycles counted as DROPS - the cycles that share one disconnect
     * addressed to everybody are one between them - and how many of those
     * were on a network that has shown no 802.11w. `spread` is the clients
     * a pattern can be read from. See PH_MAX_NETS. */
    uint32_t worst_forced = 0, drops = 0, drops_open = 0, spread = 0;
    unsigned whole_visits = 0;
    for (unsigned i = 0; i < s->n; i++) {
        const ph_pair_t *p = &s->pairs[i];
        if (!p->in_use) {
            continue;
        }
        out->forced_cycles += p->forced;
        if (pair_failing(p, ctx->now_us)) {
            out->failing_joins++;
        }
        out->pmkid_orphans += p->pmkid_orphan;
        /* Both halves of the clientless attack in ONE conversation: it
         * asked to join, the request it drew was never answered, and the
         * join was never used. See the PMKID family below. */
        if (p->pmkid_orphan && p->approach == PH_APPROACH_UNUSED &&
            p->last_orphan_us >= p->assoc_us &&
            (p->last_orphan_us - p->assoc_us) <= PH_USE_LISTEN_US) {
            whole_visits++;
        }
        out->assoc_reqs += p->assoc_req;
        out->rejoins += p->rejoin;
        if (p->approach == PH_APPROACH_UNUSED) {
            out->touch_and_go++;
            evidence_note(out, p->assoc_us, p->channel);
        } else if (p->approach == PH_APPROACH_UNKNOWN ||
                   p->approach == PH_APPROACH_WAITING) {
            out->approaches_unknown++;
        }
        if (p->forced) {
            out->victims++;
            evidence_note(out, p->last_forced_us, p->channel);
            const uint32_t own = p->forced > p->forced_shared ? p->forced - p->forced_shared
                                                              : 0u;
            drops += own;
            /* Disconnected by name, or more than once. A client that came
             * back once after a disconnect addressed to everybody was not
             * picked out by anything. */
            if (own || p->forced >= 2u) {
                spread++;
            }
            if (ctx->mfp_required || net_protected(s, p->bssid)) {
                out->notes |= PH_NOTE_MFP;
            } else {
                drops_open += own;
            }
        }
        if (p->pmkid_orphan) {
            evidence_note(out, p->last_orphan_us, p->channel);
        }

        /* How many DIFFERENT networks this station approached. Counted by
         * walking the pairs again for the same client address: the table is
         * small and bounded, and this is the one number that separates a
         * collector from a crowd. */
        if (p->assoc_req) {
            unsigned reach = 0;
            for (unsigned k = 0; k < s->n; k++) {
                const ph_pair_t *q = &s->pairs[k];
                if (q->in_use && q->assoc_req &&
                    memcmp(q->client, p->client, 6) == 0) {
                    reach++;
                }
            }
            if (reach > out->widest_reach) {
                out->widest_reach = (uint8_t)(reach > 255u ? 255u : reach);
                memcpy(out->reach_client, p->client, 6);
            }
        }
        if (p->forced > worst_forced) {
            worst_forced = p->forced;
            memcpy(out->worst_client, p->client, 6);
            memcpy(out->worst_bssid, p->bssid, 6);
        }
    }

    uint32_t score = 0;

    /* --- family: forced cycles ---------------------------------------- */
    if (drops >= 2) {
        out->families |= PH_FAM_FORCED;
        score += 30 + clamp_u32((drops - 2u) * 6u, 0, 24);
    } else if (out->forced_cycles) {
        /* Explicitly NOT a family. One disconnect followed by one reconnect is
         * what a rebooting access point looks like - and so is one
         * disconnect to everybody followed by everybody's. */
        score += 12;
    }

    /* --- family: unanswered PMKID solicitation ------------------------- */
    /* ONE IS NOT A FAMILY, AND THE HEADER ALREADY PROMISED THAT.
     *
     * "The engine requires REPETITION or BREADTH before it will use the word
     * harvest" - but this branch fired a full family, and 46 points, on a
     * single unanswered request. PMKID in message 1 is ROUTINE: it is how PMK
     * caching and fast roaming work, so every modern client solicits one every
     * time it roams. One of them is a Tuesday, not an attack.
     *
     * A lone request is still worth a couple of points - it is the shape of
     * the clientless attack - but it may not light a family and it may not on
     * its own reach a band that says somebody is collecting your handshakes. */
    if (out->pmkid_orphans >= 2) {
        out->families |= PH_FAM_PMKID;
        /* 46 clears SUSPECTED at 45 - the weight the single orphan used to
         * carry, now requiring the repetition the header always promised. */
        score += 46 + clamp_u32((out->pmkid_orphans - 2u) * 8u, 0, 20);
    } else if (whole_visits) {
        /* ...OR THE WHOLE OF IT, ONCE.
         *
         * The attack takes one visit per network: a radio asks to join, is
         * sent message 1 with the PMKID in it, and has what it came for. An
         * unused join scored 8 and an unfinished request 10, and the two
         * halves of the SAME conversation were added like any two Tuesdays:
         * the complete attack, heard from start to finish by a receiver
         * standing on its channel, read 22 and "routine when a phone roams".
         *
         * It is not two weak things. A lone unfinished request is a roam
         * whose message 2 this receiver dropped - and then the client
         * carries on talking. A lone unused join is a wrong password - and
         * then message 1 was answered. A real client sent message 1 answers
         * it; this one asked for it and did not. Once is a finding, and one
         * conversation is one reason: it cannot reach the top band. */
        out->families |= PH_FAM_PMKID;
        score += 46;
    } else if (out->pmkid_orphans == 1) {
        /* Worth a couple of points - it is the right SHAPE - but nowhere near
         * a band that says somebody is collecting your handshakes. */
        score += 10;
    }

    /* --- family: associated, took what it came for, and left ----------- */
    /* ONE IS AMBIGUOUS AND ALWAYS WILL BE. A client with the wrong password
     * associates and leaves too, and so does one that wandered out of range
     * mid-connect. Two separate approaches that both went nowhere is a
     * pattern; one is a Tuesday, exactly as with the lone PMKID above. */
    if (out->touch_and_go >= 2) {
        out->families |= PH_FAM_TOUCH_GO;
        /* 46 clears SUSPECTED at 45, matching the PMKID family: two
         * approaches that both went nowhere is the same weight of
         * evidence as two unanswered solicitations. */
        score += 46 + clamp_u32((out->touch_and_go - 2u) * 10u, 0, 24);

        /* ONE RADIO, MANY NETWORKS.
         *
         * The count above is over PAIRS, which cannot separate one station
         * that approached twenty networks from twenty phones that each
         * approached one. A client associates with the network it belongs
         * to - it does not shop - so a single address reaching across
         * several networks is the collector's own signature, and it is worth
         * more than the same number of approaches spread across a crowd. */
    } else if (out->touch_and_go == 1) {
        score += 8;
    }

    /* --- family: one radio, many networks ------------------------------
     *
     * Three is the floor because two is a phone that moved between a home and
     * a guest network, or roamed and came back. Shopping starts at three. */
    if (out->widest_reach >= 3u) {
        out->families |= PH_FAM_REACH;
        score += 24 + clamp_u32((out->widest_reach - 3u) * 8u, 0, 24);
    }

    /* --- family: the same victim, again and again ---------------------- */
    if (worst_forced >= 4) {
        out->families |= PH_FAM_REPEAT;
        score += 24;
    }

    /* --- family: breadth across victims --------------------------------
     * Of a pattern, so there has to be one: several clients back after a
     * single disconnect addressed to all of them is what that disconnect
     * does, not a tool working down a list. */
    if (spread >= 3) {
        out->families |= PH_FAM_BREADTH;
        score += 16;
    }

    /* --- honesty caps -------------------------------------------------- */

    /* Where 802.11w is in force, a forged disconnect is discarded by the
     * client - so a handshake that follows one is far more likely to be a
     * coincidence than a consequence. Discount the forced evidence hard, and
     * never let it alone carry the alarm. Only while the family rests on
     * networks that showed it: two drops on a network that showed none
     * are a family without any help from the protected ones. */
    if ((out->families & PH_FAM_FORCED) && drops_open < 2u) {
        score = (score * 65u) / 100u;
    }

    /* Plain handshake traffic is worth saying out loud but is not
     * suspicion - and it is a FLOOR, under everything above. It used to
     * apply only to a score of exactly zero, so one forced cycle (12) read
     * lower than the same handshake with nothing in front of it (22), and
     * the device said "no handshake collection in what this sweep heard"
     * of a sweep in which it had just counted one. More evidence must
     * never read as less. */
    if (out->handshakes) {
        const uint32_t least = 20 + clamp_u32(out->handshakes * 2u, 0, 12);
        if (score < least) {
            score = least;
        }
    }

    /* One family, however loud, cannot reach HARVEST LIKELY. Collection is an
     * argument built from an ordering plus a repetition; a single signal is a
     * coincidence waiting to be explained. */
    const unsigned fams = popcount8(out->families);
    /* AND ONE COUNT READ THREE WAYS IS ONE REASON.
     *
     * Forced, repeat and breadth are all the forced-cycle count: how many
     * in all, the most on one client, across how many clients. Counted as
     * three families, one client knocked off and back five times in a
     * minute lit two of them by itself and read HARVEST LIKELY 72 - "treat
     * the passphrase as exposed" - which is also one laptop with a bad
     * driver and an access point that keeps dropping it. They are a second
     * reason only when more than one client was picked out; otherwise it
     * takes a reason of another kind beside them. */
    const uint8_t of_forced = PH_FAM_FORCED | PH_FAM_REPEAT | PH_FAM_BREADTH;
    unsigned reasons = popcount8((uint8_t)(out->families & (uint8_t)~of_forced));
    if (out->families & of_forced) {
        reasons += (spread >= 2u) ? 2u : 1u;
    }
    if (reasons <= 1 && score > 62) {
        score = 62;
    }
    if (fams == 0 && score > 44) {
        score = 44;
    }

    /* A thin sweep cannot see an ordering reliably: the deauthentication may
     * have landed on a channel we had already left. */
    if ((out->notes & PH_NOTE_THIN_SWEEP) && score > 74) {
        score = 74;
    }

    score = clamp_u32(score, 0, 100);
    out->raw_score = (uint8_t)score;
    if (score > out->ceiling) {
        score = out->ceiling;
    }
    out->score = (uint8_t)score;
    out->band = band_of(out->score);

    /* ASKING FOR THE RADIO. Two reasons, and neither while the receiver is
     * already sitting on the channel in question:
     *   - a lead, rationed by ph_turn_granted() so a place that keeps
     *     producing leads that come to nothing is asked about less and less;
     *   - a finding whose evidence is still arriving. Overheard while
     *     hopping its ceiling is low by construction; camped, it is earned.
     *     That request ends by itself PH_LIVE_US after the last evidence.
     *     It is decided on the score BEFORE the ceiling: a ring losing
     *     frames pulls the ceiling under the line, and a finding that could
     *     then no longer ask for the turn that would lift it was stuck. */
    {
        const uint64_t now = ctx->now_us;
        const uint8_t lead = lead_channel(s, now);
        if (lead) {
            out->notes |= PH_NOTE_LEAD;
            if (!listening_on(s, lead) && now >= s->ask_next_us) {
                out->ask_turn = true;
                out->want_channel = lead;
            }
        }
        if (out->raw_score >= 45u && out->evidence_channel &&
            !listening_on(s, out->evidence_channel) &&
            (now == 0u || now < out->evidence_us ||
             (now - out->evidence_us) <= PH_LIVE_US)) {
            out->ask_turn = true;
            out->want_channel = out->evidence_channel;
        }
    }

    switch (out->band) {
    case PH_BAND_HARVEST_LIKELY:
        out->headline = (out->families & PH_FAM_PMKID)
                            ? "Somebody is soliciting PMKIDs and never finishing"
                        : (out->families & PH_FAM_TOUCH_GO)
                            ? "Something keeps joining this network and never using it"
                            : "Clients are being knocked off and their handshakes taken";
        break;
    case PH_BAND_SUSPECTED:
        /* THE HEADLINE MUST NAME THE EVIDENCE THAT ACTUALLY FIRED.
         *
         * On hardware this said "A handshake was captured in a way that looks
         * deliberate" while `handshakes seen` was ZERO - the touch-and-go
         * family had raised the score and the words still described the
         * handshake family. A verdict that misreports its own reason is worse
         * than a quiet one: it sends the operator looking for the wrong
         * thing. */
        /* ...and it did it again, on the board, the first time the PMKID
         * drill was overheard: one unanswered request, one unused join and
         * one radio on three networks added up to SUSPECTED with no family
         * of the first two lit, and the words fell through to the handshake
         * nobody had captured. The fall-through is now only for the case
         * that really is a forced cycle. */
        out->headline = (out->families & PH_FAM_PMKID)
                            ? "A PMKID was requested and never completed"
                        : (out->families & PH_FAM_TOUCH_GO)
                            ? "Something joined this network and never used it"
                        : out->forced_cycles
                            ? "A handshake was captured in a way that looks deliberate"
                        : (out->families & PH_FAM_REACH)
                            ? "One radio is trying several networks and using none"
                        : out->pmkid_orphans
                            ? "A PMKID was requested and never completed"
                        : out->touch_and_go
                            ? "Something joined this network and never used it"
                            : "Joins here are not followed by anything";
        break;
    case PH_BAND_HANDSHAKES:
        /* THE SAME RULE AT THE LOW END. This band is reached by plain
         * handshake traffic AND by a single lead from another family; on
         * hardware it said "Handshakes seen" over a row that read zero,
         * because one radio approaching three networks had scored it. The
         * headline names what actually scored, and says why it is ordinary. */
        out->headline = (out->families & PH_FAM_REACH)
                            ? "One radio tried several networks: often a phone roaming"
                        : (out->failing_joins && !out->forced_cycles)
                            ? "A device keeps failing to join: usually an old password"
                        : out->pmkid_orphans
                            ? "One PMKID request: routine when a phone roams"
                        : out->touch_and_go
                            ? "A device joined once and left: often a wrong password"
                        : out->forced_cycles
                            ? "One drop and rejoin: what a router reboot looks like"
                            : "Handshakes seen: normal traffic, nothing forcing them";
        break;
    case PH_BAND_QUIET:
    default:
        out->headline = "No handshake collection in what this sweep heard";
        break;
    }
}

const char *ph_band_name(ph_band_t b)
{
    switch (b) {
    case PH_BAND_QUIET:           return "QUIET";
    case PH_BAND_HANDSHAKES:      return "HANDSHAKES";
    case PH_BAND_SUSPECTED:       return "SUSPECTED";
    case PH_BAND_HARVEST_LIKELY:  return "HARVEST LIKELY";
    default:                      return "?";
    }
}

const char *ph_band_advice(ph_band_t b)
{
    switch (b) {
    case PH_BAND_QUIET:
        return "Nothing in this sweep looks like handshake collection. This "
               "receiver hears one channel at a time and a capture lasts only "
               "seconds, so that is an absence of evidence rather than proof.";
    case PH_BAND_HANDSHAKES:
        return "Handshakes were seen, which is what every device does when it "
               "joins a network. Nothing appears to be forcing them.";
    case PH_BAND_SUSPECTED:
        return "A handshake followed a disconnection closely, or a PMKID was "
               "requested and never completed. One instance has innocent "
               "explanations: a rebooting access point, a roaming client. "
               "Watch this channel and see whether it repeats.";
    case PH_BAND_HARVEST_LIKELY:
        return "The pattern repeats or spans several devices: disconnect, "
               "reconnect, capture. Treat the passphrase as exposed and plan "
               "to rotate it. Enable 802.11w so forged disconnects stop "
               "working, and prefer WPA3-SAE, where a captured handshake does "
               "not yield to offline guessing.";
    default:
        return "";
    }
}

const char *ph_family_name(unsigned family_bit)
{
    switch (family_bit) {
    case PH_FAM_FORCED:  return "forced";
    case PH_FAM_PMKID:   return "pmkid";
    case PH_FAM_TOUCH_GO: return "touch-and-go";
    case PH_FAM_REPEAT:  return "repeat";
    case PH_FAM_BREADTH: return "breadth";
    case PH_FAM_REACH:   return "reach";
    default:             return "-";
    }
}
