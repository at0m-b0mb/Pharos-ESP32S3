#include "pharos_tamper.h"

#include <string.h>

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

/* Never 0: a slot or a sender whose second is 0 has not been used. */
static uint32_t sec_of(uint64_t t_us)
{
    return (uint32_t)(t_us / 1000000ull) + 1u;
}

void ptm_reset(ptm_engine_t *e)
{
    if (e) {
        memset(e, 0, sizeof(*e));
    }
}

static bool within(uint64_t then_us, uint64_t now_us, uint32_t seconds)
{
    return then_us != 0 &&
           (now_us < then_us || (now_us - then_us) < (uint64_t)seconds * 1000000ull);
}

/* One more of something: the first of a new count when the last one is no
 * longer news. Returns true when the count began again. */
static bool count_one(uint16_t *count, uint64_t *last_us, uint64_t t_us)
{
    const bool afresh = !within(*last_us, t_us, PTM_FORGET_S);
    if (afresh) {
        *count = 0;
    }
    if (*count < UINT16_MAX) {
        (*count)++;
    }
    *last_us = t_us ? t_us : 1u;
    return afresh;
}

static void add_sat(uint16_t *v)
{
    if (*v < UINT16_MAX) {
        (*v)++;
    }
}

static void add_sat32(uint32_t *v)
{
    if (*v < UINT32_MAX) {
        (*v)++;
    }
}

/* ---- the table --------------------------------------------------------- */

static bool net_known(const ptm_net_t *n)
{
    return n->beacons >= PTM_KNOWN_BEACONS;
}

/* Has it anything a verdict would still say? */
static bool net_live(const ptm_net_t *n, uint64_t now_us)
{
    if (within(n->sw_us, now_us, PTM_FORGET_S) ||
        within(n->broken_us, now_us, PTM_FORGET_S) ||
        within(n->down_us, now_us, PTM_FORGET_S)) {
        return true;
    }
    const uint32_t now_sec = sec_of(now_us);
    for (unsigned i = 0; i < PTM_WINDOW_S; i++) {
        const ptm_slot_t *s = &n->slot[i];
        if (s->sec != 0 && now_sec >= s->sec && now_sec - s->sec < PTM_WINDOW_S &&
            (s->starts || s->commits)) {
            return true;
        }
    }
    return false;
}

static ptm_net_t *net_find(ptm_engine_t *e, const uint8_t bssid[6])
{
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        if (e->nets[i].in_use && mac_eq(e->nets[i].bssid, bssid)) {
            return &e->nets[i];
        }
    }
    return NULL;
}

/* A ROW FOR A NETWORK NOT MET BEFORE, AND WHO MAKES WAY.
 *
 * A receiver that visits a channel for a fraction of a second hears one or
 * two beacons of each network there, so what this engine knows about a
 * network is built over several laps. A table that gave a newcomer the row
 * of whoever was heard longest ago would, on a street with more networks
 * than rows, never know anybody.
 *
 * So a row is given up only by a network that has gone (unheard for
 * PTM_STALE_S) or one that never became known, and never by one with a
 * finding still standing. If nobody can make way the newcomer is turned
 * away and counted: the page says there are more networks here than it is
 * watching. */
static ptm_net_t *net_admit(ptm_engine_t *e, const uint8_t bssid[6], uint64_t t_us)
{
    ptm_net_t *victim = NULL;
    unsigned victim_rank = 2;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        ptm_net_t *n = &e->nets[i];
        if (!n->in_use) {
            victim = n;
            break;
        }
        if (net_live(n, t_us)) {
            continue;
        }
        unsigned rank;
        if (!within(n->last_us, t_us, PTM_STALE_S)) {
            rank = 0;
        } else if (!net_known(n)) {
            rank = 1;
        } else {
            continue;
        }
        if (!victim || rank < victim_rank ||
            (rank == victim_rank && n->last_us < victim->last_us)) {
            victim = n;
            victim_rank = rank;
        }
    }
    if (!victim) {
        add_sat32(&e->refused);
        e->refused_us = t_us ? t_us : 1u;
        return NULL;
    }
    memset(victim, 0, sizeof(*victim));
    memcpy(victim->bssid, bssid, 6);
    victim->in_use = true;
    victim->infra = true;
    return victim;
}

/* Losing one of these is offering less. */
#define STRENGTH (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_CAPABLE | \
                  PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_SAE)

static void net_beacon(ptm_net_t *n, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    if (!mac_eq(f->a2, f->a3)) {
        /* An ad-hoc network: each station beacons in its own name. */
        n->infra = false;
    }
    n->channel = f->ap_channel ? f->ap_channel : f->channel;
    if (f->ssid_len && f->ssid_len <= 32u) {
        memcpy(n->ssid, f->ssid, f->ssid_len);
        n->ssid[f->ssid_len] = '\0';
        n->ssid_len = f->ssid_len;
    }
    if (n->beacons < UINT16_MAX) {
        n->beacons++;
    }
    n->last_us = t_us ? t_us : 1u;

    /* WEAKER IN BETWEEN STRONGER.
     *
     * A network's owner may make it weaker, and then every beacon from that
     * day on is weaker than the strongest ever heard: counting those made a
     * changed setting an attack that never ended. What an owner cannot do
     * is send both. Beacons that offer less within PTM_BOTH_S of beacons
     * that offer everything are two transmitters under one address, and
     * each time the two meet is counted once. */
    const uint8_t now_bits = f->rsn_flags & STRENGTH;
    const bool weak = ((n->rsn_high & STRENGTH) & (uint8_t)~now_bits) != 0;
    const uint64_t other_us = weak ? n->strong_us : n->weak_us;
    const uint64_t same_us = weak ? n->weak_us : n->strong_us;
    /* A MEETING is this beacon being of the other kind than the one before
     * it. Counting every weaker beacon that followed a stronger one within
     * the five seconds made one change of setting twenty. */
    if (other_us > same_us && within(other_us, t_us, PTM_BOTH_S)) {
        count_one(&n->down, &n->down_us, t_us);
        n->anomaly_us = t_us;
    }
    if (weak) {
        n->weak_us = t_us ? t_us : 1u;
    } else {
        n->strong_us = t_us ? t_us : 1u;
    }
    n->rsn_high |= f->rsn_flags;
}

/* ---- sign-ins ---------------------------------------------------------- */

static ptm_slot_t *net_slot(ptm_net_t *n, uint32_t sec)
{
    ptm_slot_t *s = &n->slot[sec % PTM_WINDOW_S];
    if (s->sec != sec) {
        memset(s, 0, sizeof(*s));
        s->sec = sec;
    }
    return s;
}

/* The row for one sender at one network, and whether it is new to the
 * window. Each network keeps its own, so a flood at one cannot push the
 * people joining another out of memory and have them counted twice. */
static ptm_sender_t *net_sender(ptm_net_t *n, const uint8_t addr[6], uint32_t sec,
                                bool *is_new)
{
    ptm_sender_t *oldest = &n->snd[0];
    for (unsigned i = 0; i < PTM_NET_SENDERS; i++) {
        ptm_sender_t *a = &n->snd[i];
        if (a->in_use && mac_eq(a->addr, addr)) {
            *is_new = sec < a->sec || (sec - a->sec) >= PTM_WINDOW_S;
            if (*is_new) {
                a->committed = false;
            }
            a->sec = sec;
            return a;
        }
        if (!a->in_use) {
            if (oldest->in_use) {
                oldest = a;
            }
        } else if (oldest->in_use && a->sec < oldest->sec) {
            oldest = a;
        }
    }
    memset(oldest, 0, sizeof(*oldest));
    memcpy(oldest->addr, addr, 6);
    oldest->sec = sec;
    oldest->in_use = true;
    *is_new = true;
    return oldest;
}

/* ---- observe ----------------------------------------------------------- */

static unsigned kind_of(uint8_t subtype)
{
    return subtype == PHAROS_ST_BEACON ? 0u : subtype == PHAROS_ST_PROBE_RESP ? 1u : 2u;
}

void ptm_observe(ptm_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    if (!e || !f || f->type != PHAROS_FT_MGMT) {
        return;
    }
    if (e->first_us == 0) {
        e->first_us = t_us ? t_us : 1u;
    }
    e->last_us = t_us;

    /* Only a beacon earns a row. A flood of sign-ins or announcements at
     * addresses that are nobody's would otherwise fill the table with
     * networks that do not exist. */
    ptm_net_t *n = net_find(e, f->a3);
    if (f->subtype == PHAROS_ST_BEACON) {
        if (!n) {
            n = net_admit(e, f->a3, t_us);
        }
        if (n) {
            net_beacon(n, f, t_us);
        }
    }

    /* A channel-switch announcement. */
    if (f->sec_flags & PHAROS_SEC_F_CSA) {
        uint8_t why = 0;
        bool judged = false;
        if (n) {
            if (f->csa_channel == 0 || f->csa_channel > 233u) {
                why |= PTM_SW_NO_SUCH_CH;
                judged = true;
            }
            if (f->subtype == PHAROS_ST_ACTION) {
                if (net_known(n)) {
                    judged = true;
                    if (!mac_eq(f->a2, f->a3)) {
                        /* In an ordinary network only the access point
                         * announces a move. In an ad-hoc one any station
                         * may, and that is not this. */
                        if (n->infra) {
                            why |= PTM_SW_NOT_THE_AP;
                        }
                    } else if ((n->rsn_high & PHAROS_RSN_F_MFP_REQUIRED) &&
                               !(f->flags & (PHAROS_DOT11_F_PROTECTED |
                                             PHAROS_DOT11_F_MFP_SEEN))) {
                        why |= PTM_SW_IN_CLEAR;
                    }
                }
            } else {
                /* IN A BEACON OR A PROBE RESPONSE it is judged on its
                 * channel and nothing else. Beacons are never encrypted,
                 * and a network first heard in the middle of a move is
                 * ordinary. */
                judged = true;
            }
        }
        if (why) {
            if (count_one(&n->sw_bad, &n->sw_us, t_us)) {
                n->sw_flags = 0;
            }
            n->sw_flags |= why;
            n->sw_channel = f->csa_channel;
            n->anomaly_us = t_us;
        } else if (!judged) {
            add_sat32(&e->unjudged);
        }
    }

    /* A malformed element chain. */
    const unsigned kind = kind_of(f->subtype);
    if (f->sec_flags & PHAROS_SEC_F_IE_BAD) {
        if (!n || (kind == 2u && !mac_eq(f->a2, f->a3))) {
            /* No row, or a frame a client sent: a phone with a flaw is
             * not somebody forging the network. */
            add_sat32(&e->unjudged);
        } else if (n->sound[kind] >= PTM_SOUND_FRAMES) {
            count_one(&n->broken, &n->broken_us, t_us);
            n->anomaly_us = t_us;
        } else if (n->sound[kind] == 0) {
            /* Never heard well formed: the flaw is the device's own. */
            n->always_broken = true;
        }
    } else if (n && (kind != 2u || mac_eq(f->a2, f->a3))) {
        /* "Other" frames vouch for the network only when it sent them. */
        if (n->sound[kind] < UINT8_MAX) {
            n->sound[kind]++;
        }
    }

    /* A sign-in beginning. Only what is sent TO the network: its own
     * answers are not senders, and a WPA3 commit is a commit and not also a
     * sign-in frame (see pharos_ward11.c, where both were learned). */
    if (f->subtype == PHAROS_ST_AUTH && !mac_eq(f->a2, f->a3)) {
        if (!n) {
            add_sat32(&e->unjudged);
        } else {
            const uint32_t sec = sec_of(t_us);
            ptm_slot_t *s = net_slot(n, sec);
            bool is_new = false;
            ptm_sender_t *src = net_sender(n, f->a2, sec, &is_new);
            if (f->sec_flags & PHAROS_SEC_F_SAE_COMMIT) {
                add_sat(&s->commits);
                if (!src->committed) {
                    src->committed = true;
                    add_sat(&s->guessers);
                }
            } else {
                add_sat(&s->starts);
                if (is_new) {
                    add_sat(&s->senders);
                }
            }
        }
    }
}

/* ---- evaluate ---------------------------------------------------------- */

typedef struct {
    uint8_t c_switch, c_broken, c_flood, c_guess, c_downgrade;
    uint8_t families;
    uint16_t raw;
    uint16_t switch_count, broken_count, senders, frames, commits, down_count;
} net_score_t;

static uint8_t step3(uint16_t n, uint8_t one, uint8_t two, uint8_t five)
{
    return n == 0 ? 0 : n >= 5 ? five : n >= 2 ? two : one;
}

static void net_score(const ptm_net_t *n, uint64_t now_us, net_score_t *o)
{
    memset(o, 0, sizeof(*o));
    o->switch_count = within(n->sw_us, now_us, PTM_FORGET_S) ? n->sw_bad : 0;
    o->broken_count = within(n->broken_us, now_us, PTM_FORGET_S) ? n->broken : 0;
    o->down_count = within(n->down_us, now_us, PTM_FORGET_S) ? n->down : 0;

    uint32_t senders = 0, frames = 0, commits = 0, guessers = 0;
    const uint32_t now_sec = sec_of(now_us);
    for (unsigned i = 0; i < PTM_WINDOW_S; i++) {
        const ptm_slot_t *s = &n->slot[i];
        if (s->sec != 0 && now_sec >= s->sec && now_sec - s->sec < PTM_WINDOW_S) {
            senders += s->senders;
            frames += s->starts;
            commits += s->commits;
            guessers += s->guessers;
        }
    }
    o->senders = (uint16_t)(senders > UINT16_MAX ? UINT16_MAX : senders);
    o->frames = (uint16_t)(frames > UINT16_MAX ? UINT16_MAX : frames);
    o->commits = (uint16_t)(commits > UINT16_MAX ? UINT16_MAX : commits);

    o->c_switch = step3(o->switch_count, 30, 40, 50);
    o->c_broken = step3(o->broken_count, 30, 40, 50);

    /* A flood is many senders, or many frames. Fewer than eight senders in
     * five seconds is people arriving. */
    const uint8_t by_senders = senders < 8 ? 0 : senders < 16 ? 15 : senders < 32 ? 35 : 55;
    const uint8_t by_frames = frames < 150 ? 0 : frames < 500 ? 35 : 55;
    o->c_flood = by_senders > by_frames ? by_senders : by_frames;

    /* A join needs one commit, two when the access point asks again, so
     * three a sender is allowed for. What is left over is guessing; sheer
     * number is making the access point work for nobody. */
    const uint32_t over = commits > 3u * guessers ? commits - 3u * guessers : 0u;
    const uint8_t by_guesses = over < 6 ? 0 : over < 16 ? 20 : over < 31 ? 40 : 55;
    const uint8_t by_number = commits < 16 ? 0 : commits < 48 ? 20 : commits < 128 ? 40 : 55;
    o->c_guess = by_guesses > by_number ? by_guesses : by_number;

    /* Once is a setting changed while somebody listened: noted. Twice is
     * two radios taking turns. */
    o->c_downgrade = step3(o->down_count, 20, 45, 55);

    if (o->c_switch)    o->families |= PTM_FAM_SWITCH;
    if (o->c_broken)    o->families |= PTM_FAM_BROKEN;
    if (o->c_flood)     o->families |= PTM_FAM_FLOOD;
    if (o->c_guess)     o->families |= PTM_FAM_GUESS;
    if (o->c_downgrade) o->families |= PTM_FAM_DOWNGRADE;
    o->raw = (uint16_t)(o->c_switch + o->c_broken + o->c_flood + o->c_guess +
                        o->c_downgrade);
}

static unsigned bits_set(uint8_t v)
{
    unsigned n = 0;
    while (v) {
        n += v & 1u;
        v >>= 1;
    }
    return n;
}

/* What the families allow, before the receiver's share of the channel. */
static uint8_t capped(const net_score_t *s)
{
    const unsigned nfam = bits_set(s->families);
    const uint8_t cap = nfam <= 1 ? PTM_CAP_ONE_FAMILY
                      : nfam == 2 ? PTM_CAP_TWO_FAMILIES
                                  : PTM_CEILING_MAX;
    return s->raw > cap ? cap : (uint8_t)s->raw;
}

/* The network with the most to answer for: the highest capped score, then
 * the newest anomaly. */
static const ptm_net_t *worst(const ptm_engine_t *e, uint64_t now_us, net_score_t *out,
                              unsigned *accused)
{
    const ptm_net_t *best = NULL;
    uint8_t best_score = 0;
    unsigned n_accused = 0;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        const ptm_net_t *n = &e->nets[i];
        if (!n->in_use) {
            continue;
        }
        net_score_t s;
        net_score(n, now_us, &s);
        if (!s.families) {
            continue;
        }
        n_accused++;
        const uint8_t sc = capped(&s);
        if (!best || sc > best_score ||
            (sc == best_score && n->anomaly_us > best->anomaly_us)) {
            best = n;
            best_score = sc;
            if (out) {
                *out = s;
            }
        }
    }
    if (accused) {
        *accused = n_accused;
    }
    return best;
}

uint8_t ptm_subject_channel(const ptm_engine_t *e, uint64_t now_us)
{
    if (!e) {
        return 0;
    }
    const ptm_net_t *n = worst(e, now_us, NULL, NULL);
    return n ? n->channel : 0;
}

uint8_t ptm_ceiling(uint16_t dwell_permil)
{
    if (dwell_permil >= 900u) return PTM_CEILING_MAX;
    if (dwell_permil >= 600u) return PTM_CEILING_CAMPED;
    return PTM_CEILING_PASSING;
}

static ptm_band_t band_of(uint8_t score)
{
    if (score >= 70) return PTM_BAND_ATTACK_LIKELY;
    if (score >= 40) return PTM_BAND_SUSPICIOUS;
    if (score >= 20) return PTM_BAND_NOTED;
    return PTM_BAND_QUIET;
}

void ptm_evaluate(const ptm_engine_t *e, uint64_t now_us,
                  uint16_t dwell_permil, ptm_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->ceiling = ptm_ceiling(dwell_permil);
    if (!e) {
        return;
    }

    unsigned networks = 0, known = 0, always = 0;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        const ptm_net_t *n = &e->nets[i];
        if (!n->in_use) {
            continue;
        }
        networks++;
        if (net_known(n)) {
            known++;
        }
        if (n->always_broken) {
            always++;
        }
    }
    out->networks = (uint8_t)networks;
    out->known = (uint8_t)known;
    out->always_broken = (uint8_t)always;
    out->unjudged = e->unjudged;
    out->refused = e->refused;
    if (e->unjudged) {
        out->notes |= PTM_NOTE_UNJUDGED;
    }
    if (always) {
        out->notes |= PTM_NOTE_ALWAYS;
    }
    if (within(e->refused_us, now_us, PTM_STALE_S)) {
        out->notes |= PTM_NOTE_CROWDED;
    }

    net_score_t s;
    unsigned accused = 0;
    const ptm_net_t *n = worst(e, now_us, &s, &accused);
    out->accused = (uint8_t)(accused > 255u ? 255u : accused);
    if (!n) {
        return;
    }
    out->has_subject = true;
    memcpy(out->bssid, n->bssid, 6);
    memcpy(out->ssid, n->ssid, sizeof(out->ssid));
    out->channel = n->channel;
    out->last_anomaly_us = n->anomaly_us;

    out->c_switch = s.c_switch;
    out->c_broken = s.c_broken;
    out->c_flood = s.c_flood;
    out->c_guess = s.c_guess;
    out->c_downgrade = s.c_downgrade;
    out->families = s.families;
    out->switch_count = s.switch_count;
    out->switch_flags = s.switch_count ? n->sw_flags : 0;
    out->switch_channel = s.switch_count ? n->sw_channel : 0;
    out->broken_count = s.broken_count;
    out->flood_senders = s.senders;
    out->flood_frames = s.frames;
    out->guess_commits = s.commits;
    out->downgrade_count = s.down_count;

    out->raw_score = (uint8_t)(s.raw > 255u ? 255u : s.raw);
    uint8_t score = capped(&s);
    if (score > out->ceiling) {
        score = out->ceiling;
    }
    out->score = score;
    out->band = band_of(score);
}

const char *ptm_band_name(ptm_band_t band)
{
    switch (band) {
    case PTM_BAND_QUIET:         return "QUIET";
    case PTM_BAND_NOTED:         return "NOTED";
    case PTM_BAND_SUSPICIOUS:    return "SUSPICIOUS";
    case PTM_BAND_ATTACK_LIKELY: return "ATTACK LIKELY";
    }
    return "UNKNOWN";
}

const char *ptm_band_hint(ptm_band_t band)
{
    switch (band) {
    case PTM_BAND_QUIET:         return "Nothing odd heard about any network";
    case PTM_BAND_NOTED:         return "One oddity at one network";
    case PTM_BAND_SUSPICIOUS:    return "Frames this network would not send";
    case PTM_BAND_ATTACK_LIKELY: return "Someone is forging frames at this network";
    }
    return "";
}

/* The family that scored most; the order below breaks a tie. */
static uint8_t top_family(const ptm_verdict_t *v)
{
    uint8_t top = v->c_switch, fam = v->c_switch ? PTM_FAM_SWITCH : 0;
    if (v->c_downgrade > top) { top = v->c_downgrade; fam = PTM_FAM_DOWNGRADE; }
    if (v->c_flood > top)     { top = v->c_flood;     fam = PTM_FAM_FLOOD; }
    if (v->c_guess > top)     { top = v->c_guess;     fam = PTM_FAM_GUESS; }
    if (v->c_broken > top)    { fam = PTM_FAM_BROKEN; }
    return fam;
}

const char *ptm_what(const ptm_verdict_t *v)
{
    if (!v) {
        return "";
    }
    switch (top_family(v)) {
    case PTM_FAM_SWITCH:    return "a forged channel move";
    case PTM_FAM_DOWNGRADE: return "two radios, one offering less security";
    case PTM_FAM_FLOOD:     return "a flood of sign-in attempts";
    case PTM_FAM_GUESS:     return "password guessing against WPA3";
    case PTM_FAM_BROKEN:    return "malformed frames in its name";
    default:                return "";
    }
}

const char *ptm_advice(const ptm_verdict_t *v)
{
    if (!v || v->band == PTM_BAND_QUIET) {
        return "Nothing odd has been heard about any network here.";
    }
    if (v->band == PTM_BAND_NOTED) {
        return "One odd thing at one network. It can be a fault or people "
               "arriving. I am still listening.";
    }
    switch (top_family(v)) {
    case PTM_FAM_SWITCH:
        return "Something is telling this network's devices to change channel. "
               "If it is yours and devices drop off, use a cable or mobile data.";
    case PTM_FAM_DOWNGRADE:
        return "A second radio is offering this network with weaker security. "
               "Do not join it until this stops.";
    case PTM_FAM_FLOOD:
        return "Something is flooding this network with sign-in attempts. It "
               "may slow down or drop people.";
    case PTM_FAM_GUESS:
        return "Something is guessing this network's password. If it is yours, "
               "make sure the password is a long one.";
    default:
        return "Malformed frames are being sent in this network's name, which "
               "is how some devices are crashed. Keep yours updated.";
    }
}
