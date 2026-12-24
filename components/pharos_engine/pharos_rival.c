/* Pharos - Rival. See pharos_rival.h for what this lens refuses to claim. */
#include "pharos_rival.h"

#include <stdio.h>
#include <string.h>

/* ---- helpers --------------------------------------------------------- */

static bool ci_starts(const char *hay, uint8_t hlen, const char *needle)
{
    unsigned i = 0;
    for (; needle[i]; i++) {
        if (i >= hlen) {
            return false;
        }
        char a = hay[i];
        char b = needle[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) {
            return false;
        }
    }
    return true;
}

static bool ci_contains(const char *hay, uint8_t hlen, const char *needle)
{
    const unsigned nl = (unsigned)strlen(needle);
    if (nl == 0 || hlen < nl) {
        return false;
    }
    for (unsigned i = 0; i + nl <= hlen; i++) {
        if (ci_starts(&hay[i], (uint8_t)(hlen - i), needle)) {
            return true;
        }
    }
    return false;
}

/* ---- classification --------------------------------------------------
 *
 * Names only. This is deliberately a NAME test rather than an address-prefix
 * one: OUI prefixes for this hardware are widely cloned and randomised, and a
 * false positive here is worse than a miss - accusing somebody's headphones of
 * being an attack tool is how an operator learns to stop reading the screen.
 *
 * Every entry below is something that announces itself in plain words. If it
 * has been renamed, Rival will not see it, and that limitation is honest: this
 * lens finds hardware that is not hiding. */
prv_kind_t prv_classify_name(const char *name, uint8_t len, bool ble)
{
    if (!name || len == 0) {
        return PRV_KIND_NONE;
    }

    /* A Flipper Zero ships advertising "Flipper <name>" over Bluetooth. It is
     * the most capable piece of hobbyist RF hardware most defenders will ever
     * meet - and note that Bluetooth is the ONLY part of it this device can
     * hear. Its Sub-GHz, NFC and infrared radios are all invisible here. */
    if (ble && ci_starts(name, len, "flipper")) {
        return PRV_KIND_FLIPPER;
    }

    /* Boards whose NAME announces the attack. These are firmware defaults from
     * well-known deauthentication projects; somebody running one has gone out
     * of their way to install it. */
    /* "pwned" is the ESP8266 deauther's default access-point name, straight
     * from its own documentation; the rest are firmware names people install
     * deliberately. All matched as CONTAINS because forks append serials. */
    static const char *k_deauth[] = { "pwned", "deauth", "marauder", "evilportal" };
    for (unsigned i = 0; i < sizeof(k_deauth) / sizeof(k_deauth[0]); i++) {
        if (ci_contains(name, len, k_deauth[i])) {
            return PRV_KIND_DEAUTHER;
        }
    }

    /* A Pwnagotchi announces itself in a Wi-Fi beacon while it collects
     * handshakes - it is talking to other Pwnagotchi, not to you. */
    if (ci_contains(name, len, "pwnagotchi")) {
        return PRV_KIND_PWNAGOTCHI;
    }

    /* Rogue-AP appliances shipped with a default network name.
     *
     * The management network is the one the operator forgets. A Pineapple
     * brought up out of the box serves "Pineapple_XXXX" (Mark IV/V/VI/VII) or
     * "MK7_XXXX" alongside whatever it is impersonating, and the recovery AP
     * keeps the default whatever else is renamed. CONTAINS rather than starts,
     * because the serial suffix is sometimes a prefix on the clones. */
    static const char *k_rogue_ap[] = { "pineapple", "hak5", "mk7_", "mk7-",
                                        "wifipineapple" };
    for (unsigned i = 0; i < sizeof(k_rogue_ap) / sizeof(k_rogue_ap[0]); i++) {
        if (ci_contains(name, len, k_rogue_ap[i])) {
            return PRV_KIND_PINEAPPLE;
        }
    }

    /* Bare BLE serial bridges: a radio bolted to a UART. Reported as what they
     * are and never as a "skimmer" - the identical module is inside hobby
     * electronics, scoreboards and door locks, and the classic-Bluetooth
     * modules documented in card skimmers are invisible to this radio anyway.
     * See PRV_NOTE_BREDR_BLIND. */
    static const char *k_bridge[] = { "hc-05", "hc-06", "hc-08", "jdy-",
                                      "at-09", "mlt-bt05", "hm-10", "bt05",
                                      "cc41", "sh-hc-08", "rn487", "bolutek",
                                      "free2move", "linvor" };
    for (unsigned i = 0; i < sizeof(k_bridge) / sizeof(k_bridge[0]); i++) {
        if (ci_starts(name, len, k_bridge[i])) {
            return PRV_KIND_SERIAL_BRIDGE;
        }
    }

    /* Development boards left on their factory advertising name. Weak
     * evidence of anything - an ESP32 is in a thousand innocent products -
     * so it sits at the bottom of the capability order and is scored as
     * presence only. */
    static const char *k_dev[] = { "esp32", "esp-", "nodemcu", "m5stack",
                                   "wemos", "nrf connect" };
    for (unsigned i = 0; i < sizeof(k_dev) / sizeof(k_dev[0]); i++) {
        if (ci_starts(name, len, k_dev[i])) {
            return PRV_KIND_DEV_BOARD;
        }
    }
    return PRV_KIND_NONE;
}

/* THE FLIPPER SIGNATURE, TAKEN OFF THE AIR RATHER THAN OFF A FORUM.
 *
 * A Flipper Zero advertises a 16-BIT service UUID in the 0x3081..0x3083 range,
 * the low byte selecting the shell colour. Captured from a real unit sitting on
 * a desk:
 *
 *   0201 06  07 09 52 33 67 68 6f 6e  03 02 82 30  02 0a 00
 *   flags    complete name "R3ghon"   ^^^^^^^^^^^  tx power
 *                                     len 3, AD type 0x02
 *                                     (16-bit service UUID list), UUID 0x3082
 *
 * Two things that capture settled, both of which I had wrong:
 *
 *   - The pair lives in a SIXTEEN-bit UUID list (AD type 0x02/0x03). I had
 *     required it inside a 128-bit list (0x06/0x07) and would have matched
 *     nothing, ever.
 *   - The name is right there in the advertisement - and it is "R3ghon",
 *     because people rename these. Matching on a name beginning "Flipper" is
 *     therefore useless on any unit whose owner has touched the settings, which
 *     is most of them.
 *
 * Matching a whole UUID rather than scanning the payload for two loose bytes is
 * deliberate: 0x8N 0x30 would collide by chance across a room of advertisers,
 * and every false positive on this lens is an accusation pointed at a person.
 */
static bool flipper_uuid(uint16_t uuid, const char **colour)
{
    switch (uuid) {
    /* 0x3080 is the same service on a unit whose shell colour was never
     * written at the factory: the firmware builds the UUID as 0x3080 OR the
     * colour, and "unknown" is nought. A Flipper all the same. */
    case 0x3080: if (colour) *colour = "";            return true;
    case 0x3081: if (colour) *colour = "black";       return true;
    case 0x3082: if (colour) *colour = "white";       return true;
    case 0x3083: if (colour) *colour = "transparent"; return true;
    default: return false;
    }
}

/* Pull the pairing "model" or "action" code out of an advertisement, if it is
 * one of the popup-triggering kinds. Returns false when it is not.
 *
 * Watch dialogs, and the family the popular spam tools reach for on Android
 * hardware - the one this engine could not see at all.
 *
 * WHERE THE CODE IS, PER FAMILY. The diversity test counts distinct codes,
 * so reading the wrong byte does not raise a false alarm - it reads the same
 * constant from every advertisement and the test never fires. That is what
 * the Apple branch did until 2026-12-03: it took the byte after the length
 * for both messages, which is the flags byte of a Nearby Action and the
 * fixed prefix of a Proximity Pairing. Every spammed action looked like one
 * action. The layouts, from the published reverse-engineering of Apple's
 * continuity messages:
 *
 *   Nearby Action      0x0F, length, flags, ACTION TYPE, three-byte tag ...
 *   Proximity Pairing  0x07, length, prefix, DEVICE MODEL (two bytes) ...
 *
 * Apple chains several messages in one element, so they are walked; the one
 * wanted need not be first. Google's is its own published format: a Fast
 * Pair accessory that wants a pairing dialog advertises exactly its
 * three-byte model number as service data under 0xFE2C, and nothing else -
 * anything longer is the account data a pair of earbuds already in use sends
 * four times a second, which is not a request to pair and used to be counted
 * as one. */
static bool pairing_code(const uint8_t *data, uint8_t len, uint8_t *code)
{
    if (!data || len < 4) {
        return false;
    }
    uint8_t i = 0;
    while (i + 1u < len) {
        const uint8_t l = data[i];
        if (l == 0 || (uint16_t)i + 1u + l > (uint16_t)len) {
            break;
        }
        const uint8_t type = data[i + 1];
        const uint8_t *p = &data[i + 2];
        const uint8_t plen = (uint8_t)(l - 1);

        if (type == 0xFF && plen >= 5) {
            const uint16_t company = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
            if (company == 0x004C) {
                uint8_t q = 2;
                while ((uint8_t)(q + 1u) < plen) {
                    const uint8_t mtype = p[q];
                    const uint8_t mlen = p[q + 1u];
                    /* The bytes wanted must be in the element; the message
                     * need not be whole, because a tool that cuts it short
                     * is still a tool sending it. */
                    if (mtype == 0x0F && (uint16_t)q + 3u < (uint16_t)plen) {
                        *code = p[q + 3u];
                        return true;
                    }
                    if (mtype == 0x07 && (uint16_t)q + 4u < (uint16_t)plen) {
                        *code = (uint8_t)(p[q + 3u] ^ (uint8_t)(p[q + 4u] * 31u));
                        return true;
                    }
                    if ((uint16_t)q + 2u + mlen > (uint16_t)plen) {
                        break;
                    }
                    q = (uint8_t)(q + 2u + mlen);
                }
            }
            /* Microsoft Swift Pair: beacon ID 0x03, not merely company
             * 0x0006 - see above. */
            if (company == 0x0006 && plen >= 6 && p[2] == 0x03) {
                *code = p[5];
                return true;
            }
            /* Samsung EasySetup, in the two shapes that raise a dialog.
             *
             * Company 0x0075 alone is every Samsung television, phone and
             * fridge announcing something unrelated, and the byte this used
             * to take for the model is the same in every popup, so any
             * number of forged products counted as one. The popups are told
             * by the ten bytes that follow the company, and the model is
             * what comes after them:
             *
             *   earbuds  42 09 81 02 14 15 03 21 01 09  MM MM 01 MM ...
             *   watch    01 00 02 00 01 01 FF 00 00 43  MM
             *
             * Anything else from Samsung is not a request to pair. */
            if (company == 0x0075) {
                static const uint8_t k_buds[10] = { 0x42, 0x09, 0x81, 0x02, 0x14,
                                                    0x15, 0x03, 0x21, 0x01, 0x09 };
                static const uint8_t k_watch[10] = { 0x01, 0x00, 0x02, 0x00, 0x01,
                                                     0x01, 0xFF, 0x00, 0x00, 0x43 };
                if (plen >= 16 && memcmp(&p[2], k_buds, sizeof(k_buds)) == 0) {
                    *code = (uint8_t)(p[12] ^ (uint8_t)(p[13] * 31u) ^
                                      (uint8_t)(p[15] * 131u));
                    return true;
                }
                if (plen >= 13 && memcmp(&p[2], k_watch, sizeof(k_watch)) == 0) {
                    *code = p[12];
                    return true;
                }
            }
        }
        if (type == 0x16 && plen == 5) {
            const uint16_t uuid = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
            if (uuid == 0xFE2C) { /* Google Fast Pair, discoverable */
                *code = (uint8_t)(p[2] ^ (uint8_t)(p[3] * 31u) ^ (uint8_t)(p[4] * 131u));
                return true;
            }
        }
        i = (uint8_t)(i + 1u + l);
    }
    return false;
}

prv_kind_t prv_classify_adv(const uint8_t *data, uint8_t len,
                            const char **colour)
{
    if (colour) {
        *colour = "";
    }
    if (!data || len < 3) {
        return PRV_KIND_NONE;
    }
    uint8_t i = 0;
    while (i + 1u < len) {
        const uint8_t l = data[i];
        if (l == 0 || (uint16_t)i + 1u + l > (uint16_t)len) {
            break; /* malformed or truncated - stop rather than over-read */
        }
        const uint8_t type = data[i + 1];
        const uint8_t *p = &data[i + 2];
        const uint8_t plen = (uint8_t)(l - 1);

        /* 0x02 / 0x03: incomplete and complete lists of 16-bit service UUIDs,
         * little-endian, two bytes each. This is where a Flipper's is. */
        if ((type == 0x02 || type == 0x03) && plen >= 2) {
            for (uint8_t k = 0; k + 1u < plen; k += 2u) {
                const uint16_t uuid = (uint16_t)(p[k] | ((uint16_t)p[k + 1] << 8));
                /* THE SERIAL PROFILE, WHICH SURVIVES A RENAME.
                 *
                 * FFE0 (with its FFE1 characteristic) is the transparent-UART
                 * service that HM-10, CC41-A, AT-09, JDY and MLT-BT05 clones
                 * all expose. Matching it catches a module whose advertising name
                 * has been changed - which is a one-line AT command, and the
                 * first thing anybody deploying one quietly would do.
                 *
                 * Still only SERIAL_BRIDGE. The identical part is inside
                 * hobby electronics, scoreboards and door locks, and calling
                 * it a skimmer on this evidence would be inventing intent. */
                /* NOT 0xFFF0. It was matched here as "the other clone
                 * family", and the Bluetooth SIG has since allocated 0xFFF0
                 * to a door-credential standard (PKOC); it is also what a
                 * great many light strips and toys use. A badge reader or a
                 * lamp is not a serial bridge. */
                if (uuid == 0xFFE0u) {
                    return PRV_KIND_SERIAL_BRIDGE;
                }
                if (flipper_uuid(uuid, colour)) {
                    return PRV_KIND_FLIPPER;
                }
            }
        }
        /* A local name in the advertisement is still worth reading when a
         * device volunteers one - though a renamed Flipper will not match. */
        if ((type == 0x08 || type == 0x09) && plen >= 3) {
            char nm[PR_NAME_MAX + 1];
            uint8_t n = plen > PR_NAME_MAX ? PR_NAME_MAX : plen;
            memcpy(nm, p, n);
            nm[n] = 0;
            const prv_kind_t k = prv_classify_name(nm, n, true);
            if (k != PRV_KIND_NONE) {
                return k;
            }
        }
        i = (uint8_t)(i + 1u + l);
    }
    return PRV_KIND_NONE;
}

/* ---- ingest ---------------------------------------------------------- */

void prv_reset(prv_state_t *s)
{
    if (s) {
        memset(s, 0, sizeof(*s));
    }
}

static uint32_t addr_hash(const uint8_t addr[6]);
static uint8_t kind_weight(prv_kind_t k);
static uint64_t listen_clock(const prv_state_t *s, const prv_device_t *d);
static bool stale_on_listen(const prv_device_t *d, uint64_t listen_now);

/* Was this address among the last PRV_RECENT heard from this kind? Either
 * way it is now the most recent of them, and when one has to be forgotten
 * it is the one heard longest ago. */
static bool recently_heard(prv_device_t *d, uint32_t h)
{
    unsigned at = d->recent_n;
    for (unsigned k = 0; k < d->recent_n; k++) {
        if (d->recent_h[k] == h) {
            at = k;
            break;
        }
    }
    const bool seen = (at < d->recent_n);
    if (!seen) {
        if (d->recent_n < PRV_RECENT) {
            d->recent_n++;
        }
        at = d->recent_n - 1u; /* the oldest falls off the end */
    }
    for (unsigned k = at; k > 0; k--) {
        d->recent_h[k] = d->recent_h[k - 1u];
    }
    d->recent_h[0] = h;
    return seen;
}

/* THE LIST IS FULL, AND SOMETHING ELSE HAS BEEN HEARD.
 *
 * It was first come, first served, for ever: twenty-four rows, never given
 * back. Two dozen smart plugs in a block of flats took all of them in the
 * first minute, and after that a Flipper Zero on the table was not seen at
 * all, because there was no row to put it in. The lens was blinded by the
 * things it exists to shrug at.
 *
 * Two rules, in this order.
 *
 * A row whose device has GONE is a free row. Gone by the same rule the
 * count and the list use, so nothing still shown is ever taken.
 *
 * Otherwise a newcomer takes a row only from something that matters LESS
 * than it does: the least capable kind in the list, and of those the one
 * heard longest ago. Strictly less. A twenty-fifth plug does not push out
 * the first, or a street of them would take turns in the list for ever and
 * every one of them would look as if it had just arrived.
 *
 * What this does not do: twenty-four of the most capable kind, all present,
 * still shut out anything that matters no more than they do. By then the
 * verdict is as high as presence can take it, and `full` says the list is
 * not the whole room. */
static prv_device_t *make_room(prv_state_t *s, prv_kind_t kind)
{
    prv_device_t *gone = NULL, *least = NULL;
    for (unsigned i = 0; i < s->n; i++) {
        prv_device_t *d = &s->dev[i];
        if (!d->in_use) {
            return d;
        }
        if (stale_on_listen(d, listen_clock(s, d))) {
            if (!gone || d->last_us < gone->last_us) {
                gone = d;
            }
            continue;
        }
        const uint8_t w = kind_weight(d->kind);
        if (!least || w < kind_weight(least->kind) ||
            (w == kind_weight(least->kind) && d->last_us < least->last_us)) {
            least = d;
        }
    }
    if (gone) {
        return gone;
    }
    s->full = true; /* from here on something present is going unlisted */
    if (least && kind_weight(kind) > kind_weight(least->kind)) {
        return least;
    }
    return NULL;
}

static prv_device_t *admit(prv_state_t *s, const uint8_t addr[6],
                           prv_kind_t kind, int8_t rssi, bool ble,
                           uint64_t t_us)
{
    /* A DEVICE IS A KIND, NOT AN ADDRESS - see the long note in the header.
     *
     * A Flipper running pairing spam broadcasts from a fresh random address
     * for every advertisement, so a table keyed on address showed twenty-nine
     * Flippers in a room containing one. Over Bluetooth the address is not an
     * identity, so it is not used as one; `addresses` counts the rotation
     * instead, which is a finding rather than a defect.
     *
     * Wi-Fi is different: BSSIDs do not rotate, two deauther boards really are
     * two, and keying on the address there is both safe and more precise. */
    if (ble) {
        for (unsigned i = 0; i < s->n; i++) {
            prv_device_t *d = &s->dev[i];
            if (!d->in_use || !d->ble || d->kind != kind) {
                continue;
            }
            if (memcmp(d->addr, addr, 6) != 0) {
                if (!recently_heard(d, addr_hash(addr)) && d->addresses < 0xFFFFu) {
                    /* A rotation is an address never heard from this kind,
                     * not several units of it taking turns. */
                    d->addresses++;
                }
                memcpy(d->addr, addr, 6); /* the one it is using now */
            }
            return d;
        }
    } else {
        for (unsigned i = 0; i < s->n; i++) {
            if (s->dev[i].in_use && !s->dev[i].ble &&
                memcmp(s->dev[i].addr, addr, 6) == 0) {
                return &s->dev[i];
            }
        }
    }

    prv_device_t *d;
    if (s->n < PR_MAX_SIGHTINGS) {
        d = &s->dev[s->n++];
    } else {
        d = make_room(s, kind);
        if (!d) {
            return NULL;
        }
    }
    memset(d, 0, sizeof(*d));
    memcpy(d->addr, addr, 6);
    d->in_use = true;
    d->first_us = t_us;
    d->last_us = t_us;
    d->last_listen_us = s->listen_us;
    d->best_rssi = rssi;
    d->addresses = 1;
    d->recent_h[0] = addr_hash(addr); /* the first address is one of them */
    d->recent_n = 1;
    return d;
}

/* A name is only worth keeping if it is readable. Spam payloads and truncated
 * elements produce byte soup, and "Flipper \xe2\x96" on a list of hardware in
 * the room is worse than no name at all. */
static bool name_is_sane(const char *n)
{
    if (!n || !n[0]) {
        return false;
    }
    for (unsigned i = 0; n[i]; i++) {
        const unsigned char c = (unsigned char)n[i];
        if (c < 0x20u || c > 0x7Eu) {
            return false;
        }
    }
    return true;
}

static void note_time(prv_state_t *s, uint64_t t_us)
{
    if (s->first_us == 0) {
        s->first_us = t_us;
    }
    s->last_us = t_us;
}

/* ---- the hearing clock; see PRV_HEAR_FULL in the header ---------------- */
static uint16_t hear_rate(const prv_state_t *s)
{
    if (s->hear_permil == 0u || s->hear_permil > PRV_HEAR_FULL) {
        return (uint16_t)PRV_HEAR_FULL; /* never told: the wall clock */
    }
    return s->hear_permil < PRV_HEAR_MIN ? (uint16_t)PRV_HEAR_MIN : s->hear_permil;
}

uint64_t prv_heard_at(const prv_state_t *s, uint64_t t_us)
{
    if (!s) {
        return t_us;
    }
    const uint64_t r = hear_rate(s);
    if (t_us >= s->hear_wall_us) {
        /* Never told: 0 + (t - 0) * 1000 / 1000, which is t exactly. */
        return s->hear_us + ((t_us - s->hear_wall_us) * r) / PRV_HEAR_FULL;
    }
    /* An event stamped just before the rate last changed (it was waiting
     * in a ring). Read backwards at today's rate and never below zero. */
    const uint64_t back = ((s->hear_wall_us - t_us) * r) / PRV_HEAR_FULL;
    return back < s->hear_us ? s->hear_us - back : 0ull;
}

void prv_hearing(prv_state_t *s, uint16_t permil, uint64_t now_us)
{
    if (!s) {
        return;
    }
    if (permil < PRV_HEAR_MIN) {
        permil = (uint16_t)PRV_HEAR_MIN;
    }
    if (permil > PRV_HEAR_FULL) {
        permil = (uint16_t)PRV_HEAR_FULL;
    }
    if (permil == hear_rate(s)) {
        return;
    }
    /* Bring the clock up to now at the OLD rate, then change the rate: what
     * was heard before this instant keeps the age it earned. */
    const uint64_t at = prv_heard_at(s, now_us);
    if (now_us >= s->hear_wall_us) {
        s->hear_us = at;
        s->hear_wall_us = now_us;
    }
    s->hear_permil = permil;
}

void prv_new_room(prv_state_t *s, uint64_t now_us)
{
    if (s) {
        s->new_room_until_us = prv_heard_at(s, now_us) + PRV_NEW_ROOM_US;
        /* And what the last room wore is not what this one wears. */
    }
}

/* The spam windows, emptied. The hardware table is kept - a Flipper on the
 * desk is still on the desk. */
static void windows_empty(prv_state_t *s, uint64_t now_us)
{
    s->adv_sec = 0;
    s->adv_slot = 0;
    memset(s->adv_distinct, 0, sizeof(s->adv_distinct));
    memset(s->adv_slot_sec, 0, sizeof(s->adv_slot_sec));
    /* Who has been heard is NOT emptied, for the reason the address table
     * below is not: the room did not arrive with the turn. A flood does not
     * need the help - every address it sends is one nobody has heard. */
    s->pair_n_models = 0;
    memset(s->pair_adv_cnt, 0, sizeof(s->pair_adv_cnt));
    memset(s->pair_adv_sec, 0, sizeof(s->pair_adv_sec));
    /* The address table is NOT emptied. Emptying it made every accessory
     * in the room a new address again at the start of every turn, and a
     * room of slow advertisers then read as churn for the first seconds of
     * each one (measured in a fixture: sixteen of them, an alarm on most
     * turns). They stay known; only what is first heard from here on can
     * be fresh. */
    s->pair_floor_us = prv_heard_at(s, now_us);
    s->coh_n = 0;
    s->coh_n_names = 0;
    s->coh_flood_us = 0;
}

/* ---- what the room wears; see PRV_KEEN_MODELS in the header ------------ */
/* One overheard judgement's worth of the room. A window is PRV_SPAM_WINDOW_US
 * of heard time, the same length the counts themselves are kept for. */
static void room_learn(prv_state_t *s, uint8_t models, uint64_t h_now)
{
    if (!s->room_open) {
        s->room_open = true;
        s->room_now = 0;
        s->room_h_us = h_now;
    } else if (h_now < s->room_h_us || (h_now - s->room_h_us) >= PRV_SPAM_WINDOW_US) {
        s->room_wears = s->room_now;
        s->room_known = true;
        s->room_now = 0;
        s->room_h_us = h_now;
    }
    if (models > s->room_now) {
        s->room_now = models;
    }
}

/* ---- the turn is the judge; see PRV_NOTE_LEAD in the header ------------ */
void prv_turn_begin(prv_state_t *s, uint64_t now_us)
{
    if (!s) {
        return;
    }
    prv_hearing(s, (uint16_t)PRV_HEAR_FULL, now_us);
    /* Whatever was overheard got this turn asked for, and may not also be
     * the evidence it is judged on. */
    windows_empty(s, now_us);

    s->turn_led = !s->confirmed && s->lead_us && now_us >= s->lead_us &&
                  (now_us - s->lead_us) < 2000000ull;
    s->turn_hinted = !s->confirmed && s->hint_us && now_us >= s->hint_us &&
                     (now_us - s->hint_us) < 2000000ull;
    s->turn_keen = s->keen_us && now_us >= s->keen_us &&
                   (now_us - s->keen_us) < 2000000ull;
    s->turn_models = 0;
    memset(s->hint_t, 0, sizeof(s->hint_t));
    s->turns = true;
    s->on_turn = true;
    s->turn_saw = false;
    s->turn_us = now_us;
}

void prv_turn_end(prv_state_t *s, uint64_t now_us, uint16_t permil_after)
{
    if (!s) {
        return;
    }
    if (s->on_turn) {
        const bool whole = now_us >= s->turn_us &&
                           (now_us - s->turn_us) >= PRV_SPAM_WINDOW_US;
        if (s->turn_saw) {
            s->lead_gap_us = 0;
            s->hint_gap_us = 0;
            s->keen_gap_us = 0;
        } else {
            /* A look that found nothing saw the room, and what the room is
             * wearing. */
            s->room_wears = s->turn_models;
            s->room_known = true;
            if (s->turn_keen) {
                const uint64_t g = s->keen_gap_us * 2ull;
                s->keen_gap_us = !g ? PRV_KEEN_GAP_US
                               : (g > PRV_LEAD_GAP_MAX_US) ? PRV_LEAD_GAP_MAX_US : g;
            }
            if (s->turn_hinted) {
                const uint64_t g = s->hint_gap_us * 2ull;
                s->hint_gap_us = !g ? PRV_HINT_GAP_US
                               : (g > PRV_LEAD_GAP_MAX_US) ? PRV_LEAD_GAP_MAX_US : g;
            }
            if (whole) {
                /* It listened for a whole window with its own scan and did
                 * not see it. Whatever was standing, is not. */
                s->confirmed = false;
            }
            if (s->turn_led) {
                /* A lead that was not borne out waits longer next time. */
                const uint64_t g = s->lead_gap_us * 2ull;
                s->lead_gap_us = !g ? PRV_LEAD_GAP_US
                               : (g > PRV_LEAD_GAP_MAX_US) ? PRV_LEAD_GAP_MAX_US : g;
            }
        }
    }
    s->turns = true;
    s->on_turn = false;
    s->turn_led = false;
    s->turn_hinted = false;
    s->turn_keen = false;
    s->turn_us = now_us;
    prv_hearing(s, permil_after, now_us);
    /* A window of the room begins again here, so that the first keen wait
     * (PRV_KEEN_GAP_US) is over before it closes: a keen lead that is still
     * there when its wait is up gets its second look before what it shows
     * is taken for the room. */
    s->room_open = false;
}

static prv_band_t band_of(uint8_t score)
{
    if (score >= 60) return PRV_BAND_ACTIVE;
    if (score >= 40) return PRV_BAND_CAPABLE;
    if (score >= 20) return PRV_BAND_NOTED;
    return PRV_BAND_QUIET;
}

/* Enough of them, lately, and most of them from one place? The share is the
 * flood test's own (PRV_COHERE_SHARE), and it is what a crowd fails: its
 * strangers are at every distance at once. See PRV_HINT_ADDRS. */
static bool hinted(const prv_state_t *s, uint64_t now_us)
{
    int8_t r[PRV_HINT_SLOTS];
    unsigned n = 0, best = 0;
    for (unsigned i = 0; i < PRV_HINT_SLOTS; i++) {
        if (s->hint_t[i] && now_us >= s->hint_t[i] &&
            now_us - s->hint_t[i] < PRV_HINT_WINDOW_US) {
            r[n++] = s->hint_rssi[i];
        }
    }
    for (unsigned i = 0; i < n; i++) {
        unsigned k = 0;
        for (unsigned j = 0; j < n; j++) {
            const int d = (int)r[j] - (int)r[i];
            k += (d >= 0 && d < PRV_COHERE_DB) ? 1u : 0u;
        }
        best = k > best ? k : best;
    }
    return best >= PRV_HINT_ADDRS && best * 100u >= n * PRV_COHERE_SHARE;
}

/* A standing finding the windows do not show at this moment: say it again
 * anyway? For as long as there is a reason to think it is only a moment.
 *
 *   SEEN LATELY    One judgement with the windows empty is not the end of
 *                  it. On a turn it takes a whole window without it, so that
 *                  a slow attack does not flicker; while overhearing, see
 *                  PRV_SUSTAIN_GRACE_US.
 *   STILL JUDGING  A turn starts with its windows empty and needs a whole
 *                  one to have looked. A finding that blinks off at the
 *                  start of every turn is one its operator stops believing.
 *
 * STILL JUDGING ENDS WITH THE WINDOW, NOT WITH THE TURN. It used to last
 * until prv_turn_end(), and a lens opened by hand has a turn that does not
 * end: the first attack stood until somebody left the page, and the second
 * was never told. */
static bool still_standing(const prv_state_t *s, const prv_verdict_t *shown,
                           uint64_t now_us, uint64_t h_now)
{
    if (!s->confirmed || !shown || !(shown->families & PRV_FAM_ACTIVE)) {
        return false;
    }
    const uint64_t grace = s->on_turn ? PRV_SPAM_WINDOW_US : PRV_SUSTAIN_GRACE_US;
    if (h_now >= s->raw_us && (h_now - s->raw_us) < grace) {
        return true;
    }
    return s->on_turn && (now_us < s->turn_us ||
                          (now_us - s->turn_us) < PRV_SPAM_WINDOW_US);
}

/* Two tells within PRV_LET_GO_US of listening, up to now. */
static bool tells_alive(const prv_state_t *s)
{
    return s->tell_n >= 2u && s->listen_us >= s->tell_listen_us[1] &&
           (s->listen_us - s->tell_listen_us[1]) <= PRV_LET_GO_US;
}

/* Is the busiest address hammering? Then what the windows show needs no
 * tell to be real: see PRV_LET_GO_US. */
static bool hammering(const prv_verdict_t *v)
{
    return v->pair_worst_addr >= PRV_SPAM_PAIR_RATE;
}

/* The verdict with nothing being done in it: the tools that are here. */
static void presence_only(prv_verdict_t *v, uint16_t doing)
{
    v->families = (uint8_t)(v->families & ~(PRV_FAM_ACTIVE | PRV_FAM_ONE_RADIO));
    v->notes = (uint16_t)(v->notes & ~doing);
    v->score = v->presence_score;
    v->raw_score = v->presence_score;
    v->band = band_of(v->score);
    v->headline = prv_band_advice(v->band);
}

static void settle(prv_state_t *s, const prv_verdict_t *shown, uint64_t now_us,
                   prv_verdict_t *v)
{
    v->ask_turn = false;
    const bool raw = (v->families & PRV_FAM_ACTIVE) != 0;
    const uint16_t doing = PRV_NOTE_PAIR_SPAM | PRV_NOTE_SPAM | PRV_NOTE_COHERENT |
                           PRV_NOTE_MANY_NAMES | PRV_NOTE_NAMES_FORGED;

    /* AN ECHO: the windows still hold it, tells were feeding it, and none
     * has been heard for PRV_LET_GO_US of listening. It stopped. (On a turn
     * it does not come to this: the windows there keep the wall clock and
     * have drained first. And nothing need be said about `confirmed`: the
     * next judgement finds nothing standing and withdraws it.) */
    if (raw && tells_alive(s)) {
        s->tell_fed = true;
    } else if (raw && s->tell_fed && !hammering(v)) {
        windows_empty(s, now_us);
        presence_only(v, doing);
        s->tell_fed = false;
        return;
    }
    if (!raw) {
        s->tell_fed = false;
    }

    const uint64_t h_now = prv_heard_at(s, now_us);
    if (raw) {
        s->raw_us = h_now;
    }

    if (s->on_turn && v->pair_models > s->turn_models) {
        s->turn_models = v->pair_models;
    }
    if (!raw) {
        if (still_standing(s, shown, now_us, h_now)) {
            *v = *shown;
            v->ask_turn = false;
            v->notes = (uint16_t)((v->notes | PRV_NOTE_SUSTAINED) & ~PRV_NOTE_LEAD);
        } else {
            s->confirmed = false;
            room_learn(s, v->pair_models, h_now);
        }
        return;
    }
    if (s->on_turn) {
        /* Its own scan, its own windows: this is the judgement. */
        s->turn_saw = true;
        s->confirmed = true;
        return;
    }

    /* Only overhearing. */
    if (s->confirmed) {
        v->notes |= PRV_NOTE_SUSTAINED;
        return;
    }
    /* A lead. Shown as presence and nothing more. */
    if (!s->lead_us || now_us < s->lead_us ||
        (now_us - s->lead_us) > PRV_LEAD_GAP_MAX_US) {
        s->lead_gap_us = 0; /* the first in a long while: no waiting */
    }
    s->lead_us = now_us;
    /* Before the verdict is cut down to presence: is this the crowd's lead
     * again, or one with models the room has never worn? */
    const uint64_t since = now_us >= s->turn_us ? now_us - s->turn_us : 0ull;
    const bool keen = s->room_known &&
                      v->pair_models >= (unsigned)s->room_wears + PRV_KEEN_MODELS;
    if (keen && (!s->keen_us || now_us < s->keen_us ||
                 (now_us - s->keen_us) > PRV_LEAD_GAP_MAX_US)) {
        s->keen_gap_us = 0; /* the first in a long while */
    }
    const bool keen_free = keen && now_us >= s->turn_us && since >= s->keen_gap_us;
    if (!keen_free) {
        /* The room, or a look has just said so: see PRV_KEEN_GAP_US. */
        room_learn(s, v->pair_models, h_now);
    }
    presence_only(v, doing);
    v->notes |= PRV_NOTE_LEAD;
    v->ask_turn = (now_us >= s->turn_us) && since >= s->lead_gap_us;
    if (keen_free) {
        v->ask_turn = true;
        s->keen_us = now_us;
    }
}

void prv_settle(prv_state_t *s, const prv_verdict_t *shown, uint64_t now_us,
                prv_verdict_t *v)
{
    if (!s || !v || !s->turns) {
        return;
    }
    /* What the windows themselves show, before a standing finding is
     * carried over a moment with them empty: that is not hearing it. */
    const bool raw = (v->families & PRV_FAM_ACTIVE) != 0;
    settle(s, shown, now_us, v);
    if (raw && v->band >= PRV_BAND_ACTIVE) { /* a lead is shown below this */
        /* When it was last HEARD, where tells say when that was: the
         * windows go on holding an attack after its last advertisement. */
        const uint64_t at = (s->tell_fed && !hammering(v) && s->tell_wall_us &&
                             s->tell_wall_us <= now_us) ? s->tell_wall_us : now_us;
        if (at > s->active_us) {
            s->active_us = at;
        }
    }
    v->active_us = s->active_us;
    if (!s->on_turn && !s->confirmed && hinted(s, now_us)) {
        if (!s->hint_us || now_us < s->hint_us ||
            now_us - s->hint_us > PRV_LEAD_GAP_MAX_US) {
            s->hint_gap_us = 0; /* the first in a long while */
        }
        s->hint_us = now_us;
        /* Nor while a lead is waiting: a room that has fooled the full test
         * says nothing by failing a smaller one. */
        const uint64_t gap = s->hint_gap_us > s->lead_gap_us ? s->hint_gap_us
                                                             : s->lead_gap_us;
        if (now_us >= s->turn_us && now_us - s->turn_us >= gap) {
            v->ask_turn = true;
        }
    }
}

/* FNV-1a. Both spam tests answer only "how many DIFFERENT ones", never
 * "which", so addresses and names are stored as hashes - keeping the values
 * would be retaining identifying material for no purpose. Zero is reserved to
 * mark an empty slot. */
static uint32_t fnv_bytes(const uint8_t *p, unsigned n)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static uint32_t addr_hash(const uint8_t addr[6])
{
    return fnv_bytes(addr, 6);
}

/* Has this address been heard before? Remembers it either way. See
 * PRV_KNOWN_BITS. `h_us` is the hearing clock. */
static bool known_before(prv_state_t *s, uint32_t h, uint64_t h_us)
{
    if (h_us >= s->known_gen_us && (h_us - s->known_gen_us) >= PRV_KNOWN_GEN_US) {
        if ((h_us - s->known_gen_us) >= 2ull * PRV_KNOWN_GEN_US) {
            memset(s->known, 0, sizeof(s->known)); /* nobody heard for that long */
        } else {
            s->known_gen = (uint8_t)(1u - (s->known_gen & 1u));
            memset(s->known[s->known_gen], 0, sizeof(s->known[0]));
        }
        s->known_gen_us = h_us;
    }
    const uint32_t a = h % PRV_KNOWN_BITS;
    const uint32_t b = ((h * 2654435761u) >> 7) % PRV_KNOWN_BITS;
    bool known = false;
    for (unsigned g = 0; g < 2u; g++) {
        if ((s->known[g][a / 32u] & (1u << (a % 32u))) &&
            (s->known[g][b / 32u] & (1u << (b % 32u)))) {
            known = true;
        }
    }
    uint32_t *cur = s->known[s->known_gen & 1u];
    cur[a / 32u] |= 1u << (a % 32u);
    cur[b / 32u] |= 1u << (b % 32u);
    return known;
}

static uint32_t str_hash(const char *s)
{
    unsigned n = 0;
    while (s[n] && n < 64u) n++;
    return fnv_bytes((const uint8_t *)s, n);
}

/* ---- payload-independent spam: one radio wearing many addresses -------
 *
 * See the long note in pharos_rival.h. The short version: an attacker writes
 * the address, the world writes the signal level, so a flood of addresses
 * from one transmitter arrives in a tight level band and a room full of real
 * accessories does not.
 */
static void cohere_expire(prv_state_t *s, uint64_t now_us)
{
    unsigned w = 0;
    for (unsigned i = 0; i < s->coh_n; i++) {
        if (now_us - s->coh_us[i] < PRV_COHERE_WINDOW_US) {
            s->coh_addr_h[w] = s->coh_addr_h[i];
            s->coh_rssi[w] = s->coh_rssi[i];
            s->coh_us[w] = s->coh_us[i];
            s->coh_hits[w] = s->coh_hits[i];
            s->coh_new[w] = s->coh_new[i];
            w++;
        }
    }
    s->coh_n = (uint8_t)w;

    w = 0;
    for (unsigned i = 0; i < s->coh_n_names; i++) {
        if (now_us - s->coh_name_us[i] < PRV_COHERE_WINDOW_US) {
            s->coh_name_h[w] = s->coh_name_h[i];
            s->coh_name_us[w] = s->coh_name_us[i];
            w++;
        }
    }
    s->coh_n_names = (uint8_t)w;
}

/* One radio wearing many addresses: is it here, and what does it look like? */
typedef struct {
    bool found;
    bool whole_room; /* measured against everybody, not only strangers */
    unsigned n;      /* addresses at one level ...                     */
    int8_t rssi;     /* ... and the level                              */
} prv_one_radio_t;

static prv_one_radio_t find_one_radio(const prv_state_t *s, uint64_t now_us);

/* THE TABLE IS FULL OF THE ROOM, AND SOMEBODY NEVER HEARD BEFORE HAS SPOKEN.
 *
 * It emptied only by age, and a full room refreshes every slot every
 * second: with 160 or more ordinary devices in range it was permanently
 * full of them, a flood's addresses were dropped at the door, and the one
 * test that sees a flood of rotating names counted nothing at all. A hall
 * full of people is exactly where somebody does this.
 *
 * So a STRANGER takes a slot. From a device that has shown itself to be
 * one - heard too often to be a flood's address, so it was not being
 * counted anyway - and of those the one heard longest ago; and when the
 * table holds nothing but the seldom-heard, from the one heard longest
 * ago. Returns the slot.
 *
 * ONLY A STRANGER. A known address that is not in the table is somebody
 * the table turned out, speaking again, and if that could take a slot back
 * a full room would go round and round in here, every device in it for
 * ever newly arrived and heard once: which is what a flood looks like. The
 * room would be called one.
 *
 * When the flood stops, its addresses age out and the people it pushed out
 * come back in as the slots fall free. For the three seconds that takes,
 * where they all sit at one distance, they still read as one radio: a
 * finding that has just been made stands a little longer, and no new one
 * is made. */
static unsigned cohere_make_room(const prv_state_t *s)
{
    unsigned v = 0;
    bool v_device = false;
    for (unsigned i = 0; i < s->coh_n; i++) {
        const bool device = s->coh_hits[i] > PRV_COHERE_MAX_HITS;
        if (i == 0 || (device && !v_device) ||
            (device == v_device && s->coh_us[i] < s->coh_us[v])) {
            v = i;
            v_device = device;
        }
    }
    return v;
}

/* A ROOM HEARD FOR THE FIRST TIME IS LEARNED, NOT COUNTED - here as well.
 *
 * At power-on every device in range is newly in this table and heard once.
 * Where they sit at about one distance, a lecture hall or a train carriage,
 * that is many addresses at one level: twenty of them were called one radio
 * wearing many addresses, at 66, for the first three seconds of a session,
 * and for ten where they advertise slowly. prv_new_room() already says the
 * room is new and the count of new addresses waits for it; this table did
 * not. While it lasts, whoever is heard goes in as a device.
 *
 * A flood already running at switch-on is learned with the rest for those
 * few seconds, and called from its first address after them. */
static bool cohere_learning(const prv_state_t *s, uint64_t t_us)
{
    return s->new_room_until_us && t_us < s->new_room_until_us;
}

static void cohere_note(prv_state_t *s, const uint8_t addr[6], bool stranger,
                        const char *name, int8_t rssi, uint64_t t_us)
{
    cohere_expire(s, t_us);

    /* NO EARLY RETURNS PAST THIS POINT.
     *
     * Both the address and the name lookups below used to `return` on a hit,
     * which meant the latch at the bottom was reached only by the FIRST
     * sighting of each - so a steady flood, whose addresses and names are
     * quickly all known, stopped latching almost immediately. The verdict
     * then oscillated between IN USE and CAPABLE while nothing changed. */
    bool fresh_addr = true;
    const uint32_t h = addr_hash(addr);
    for (unsigned i = 0; i < s->coh_n; i++) {
        if (s->coh_addr_h[i] == h) {
            s->coh_us[i] = t_us; /* same address again: refresh, do not add */
            if (s->coh_hits[i] < 0xFFu) {
                s->coh_hits[i]++;
            }
            fresh_addr = false;
            break;
        }
    }
    if (fresh_addr) {
        unsigned at = s->coh_n;
        if (at >= PRV_COHERE_SLOTS && stranger) {
            at = cohere_make_room(s);
        }
        if (at < PRV_COHERE_SLOTS) {
            s->coh_addr_h[at] = h;
            s->coh_rssi[at] = rssi;
            s->coh_us[at] = t_us;
            /* Everybody in a room that is being heard for the first time
             * is a device, not an arrival: see cohere_learning(). */
            s->coh_hits[at] = cohere_learning(s, t_us)
                                  ? (uint8_t)(PRV_COHERE_MAX_HITS + 1u) : 1u;
            s->coh_new[at] = stranger;
            if (at == s->coh_n) {
                s->coh_n++;
            }
        }
    }

    /* Names are tracked alongside, not per-address: the question is how many
     * DIFFERENT names the flood is wearing. An empty name is not one. */
    if (name && name[0]) {
        bool fresh_name = true;
        const uint32_t nh = str_hash(name);
        for (unsigned i = 0; i < s->coh_n_names; i++) {
            if (s->coh_name_h[i] == nh) {
                s->coh_name_us[i] = t_us;
                fresh_name = false;
                break;
            }
        }
        if (fresh_name && s->coh_n_names < PRV_NAME_SLOTS) {
            s->coh_name_h[s->coh_n_names] = nh;
            s->coh_name_us[s->coh_n_names] = t_us;
            s->coh_n_names++;
        }
    }

    /* Latch here, where the state is writable, rather than deciding afresh in
     * every evaluation. See PRV_FLOOD_HOLD_US. */
    /* The latch applies the SAME rule as the verdict. Latching on the count
     * alone would hold a crowd as a flood for PRV_FLOOD_HOLD_US after the
     * verdict had already stopped calling it one - the screen would disagree
     * with itself, and the stale half would be the alarming one. */
    if (find_one_radio(s, t_us).found) {
        s->coh_flood_us = t_us;
    }
}

/* COUNTED AT A MOMENT IN TIME, because the table is only COMPACTED on the
 * write path.
 *
 * cohere_expire() runs from cohere_note(), which runs when an advertisement
 * arrives. Read without an age check, a flood that has finished keeps being
 * counted for as long as BLE stays quiet - and quiet is exactly what follows a
 * flood being switched off. The rate ring beside this had the same fault and
 * the same fix. */
static bool coh_fresh(const prv_state_t *s, unsigned i, uint64_t now_us)
{
    return now_us >= s->coh_us[i] &&
           (now_us - s->coh_us[i]) < PRV_COHERE_WINDOW_US;
}

/* How many slots are still inside the window - the denominator that goes with
 * the peak above. Counting the whole table against a freshly-counted peak
 * would understate the share and read a real flood as a crowd. */
static unsigned cohere_live(const prv_state_t *s, uint64_t now_us)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s->coh_n; i++) {
        if (coh_fresh(s, i, now_us)) {
            n++;
        }
    }
    return n;
}

static unsigned cohere_live_names(const prv_state_t *s, uint64_t now_us)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s->coh_n_names; i++) {
        if (now_us >= s->coh_name_us[i] &&
            (now_us - s->coh_name_us[i]) < PRV_COHERE_WINDOW_US) {
            n++;
        }
    }
    return n;
}

/* Heard only a few times, so it can be a flood's: see coh_hits. And, when
 * only strangers are asked about, never heard before that. */
static bool coh_counts(const prv_state_t *s, unsigned i, uint64_t now_us,
                       bool strangers)
{
    return coh_fresh(s, i, now_us) && s->coh_hits[i] <= PRV_COHERE_MAX_HITS &&
           (!strangers || s->coh_new[i]);
}

/* The densest PRV_COHERE_DB-wide band of levels: how many addresses sit in
 * it, and where it starts. Counted by level first, because this runs for
 * every advertisement and comparing each address with every other one stopped
 * being cheap when the table grew. `of` is how many were counted at all. */
static unsigned cohere_peak(const prv_state_t *s, uint64_t now_us, bool strangers,
                            int8_t *at_rssi, unsigned *of)
{
    uint8_t at[256 + PRV_COHERE_DB];
    memset(at, 0, sizeof(at));
    unsigned total = 0, best = 0;
    int8_t best_r = 0;
    for (unsigned i = 0; i < s->coh_n; i++) {
        if (coh_counts(s, i, now_us, strangers)) {
            at[(int)s->coh_rssi[i] + 128]++;
            total++;
        }
    }
    for (unsigned i = 0; i < s->coh_n; i++) {
        if (!coh_counts(s, i, now_us, strangers)) {
            continue;
        }
        unsigned n = 0;
        for (int d = 0; d < PRV_COHERE_DB; d++) {
            n += at[(int)s->coh_rssi[i] + 128 + d];
        }
        if (n > best) {
            best = n;
            best_r = s->coh_rssi[i];
        }
    }
    *at_rssi = best_r;
    *of = total;
    return best;
}

/* Large enough AND a large enough share: of the whole room, or failing that
 * of the strangers in it. See PRV_COHERE_SHARE. */
static prv_one_radio_t find_one_radio(const prv_state_t *s, uint64_t now_us)
{
    prv_one_radio_t r = { false, false, 0, 0 };
    unsigned seldom = 0;
    r.n = cohere_peak(s, now_us, false, &r.rssi, &seldom);
    if (r.n < PRV_COHERE_ADDRS) {
        return r; /* and strangers are fewer still */
    }
    if (r.n * 100u >= cohere_live(s, now_us) * PRV_COHERE_SHARE) {
        r.found = r.whole_room = true;
        return r;
    }
    int8_t at = 0;
    unsigned strangers = 0;
    const unsigned n = cohere_peak(s, now_us, true, &at, &strangers);
    if (n >= PRV_COHERE_ADDRS && n * 100u >= strangers * PRV_STRANGER_SHARE) {
        r.found = true;
        r.n = n;
        r.rssi = at;
    }
    return r;
}

/* One more thing no settled room does. Kept on a turn as well as off it:
 * see PRV_LET_GO_US. */
static void tell_note(prv_state_t *s, uint64_t t_us)
{
    s->tell_listen_us[1] = s->tell_listen_us[0];
    s->tell_listen_us[0] = s->listen_us;
    if (s->tell_n < 2u) {
        s->tell_n++;
    }
    if (t_us > s->tell_wall_us) {
        s->tell_wall_us = t_us;
    }
}

/* One more thing no settled room does, while only overhearing. */
static void hint_note(prv_state_t *s, int8_t rssi, uint64_t t_us)
{
    tell_note(s, t_us);
    if (s->turns && !s->on_turn) {
        s->hint_t[s->hint_i] = t_us;
        s->hint_rssi[s->hint_i] = rssi;
        s->hint_i = (uint8_t)((s->hint_i + 1u) % PRV_HINT_SLOTS);
    }
}

void prv_observe_ble_adv(prv_state_t *s, const uint8_t addr[6], const char *name,
                         const uint8_t *adv, uint8_t adv_len, int8_t rssi,
                         uint64_t t_us)
{
    prv_observe_ble_adv_from(s, addr, false, name, adv, adv_len, rssi, t_us);
}

void prv_observe_ble_adv_from(prv_state_t *s, const uint8_t addr[6],
                              bool addr_public, const char *name,
                              const uint8_t *adv, uint8_t adv_len, int8_t rssi,
                              uint64_t t_us)
{
    if (!s || !addr) {
        return;
    }
    note_time(s, t_us);

    /* EVERYTHING BELOW, DOWN TO THE CLASSIFIER, IS STAMPED ON THE HEARING
     * CLOCK: `h_us`, not `t_us`. These are the spam windows, and a window of
     * evidence is measured in time heard - see PRV_HEAR_FULL. An engine that
     * was never told how much it hears has h_us == t_us. */
    const uint64_t h_us = prv_heard_at(s, t_us);
    const bool hear_full = (hear_rate(s) == PRV_HEAR_FULL);

    /* Advertisement-rate bookkeeping, for the spam test. Counted per second
     * heard across ALL advertisers, because BLE spam is characterised by a
     * flood of short-lived addresses rather than by one loud one - and
     * counted as addresses NEVER HEARD BEFORE, because that is what tells a
     * flood from a full room. See PRV_KNOWN_BITS. */
    const uint32_t sec = (uint32_t)(h_us / 1000000ull);
    if (sec != s->adv_sec) {
        s->adv_sec = sec;
        s->adv_slot = (uint8_t)((s->adv_slot + 1u) % 8u);
        s->adv_distinct[s->adv_slot] = 0;
    }
    const bool stranger = !known_before(s, addr_hash(addr), h_us) &&
                          !(s->new_room_until_us && h_us < s->new_room_until_us);
    if (stranger) {
        s->adv_distinct[s->adv_slot]++;
        hint_note(s, rssi, t_us);
    }
    s->adv_slot_sec[s->adv_slot] = sec; /* so a stale slot can be told apart */

    /* Every advertisement feeds the coherence test, whatever it carries. */
    cohere_note(s, addr, stranger, name, rssi, h_us);

    /* Pairing-popup spam, into a window that slides. Each model carries its
     * own last-seen stamp and the advertisements go into per-second buckets;
     * nothing is reset wholesale, so a steady attack produces a steady
     * reading instead of a sawtooth. */
    {
        uint8_t code = 0;
        if (pairing_code(adv, adv_len, &code)) {
            const uint8_t slot = (uint8_t)(sec % 8u);
            if (s->pair_adv_sec[slot] != sec) {
                s->pair_adv_sec[slot] = sec;
                s->pair_adv_cnt[slot] = 0;
            }
            s->pair_adv_cnt[slot]++;

            /* And WHICH address it came from, because the spam that repeats a
             * single payload is invisible to the diversity test below and
             * obvious here: real accessories keep an address for minutes,
             * these tools draw a fresh one per advertisement. */
            /* Set when this address had just been sending another model:
             * `was` is the one it dropped. See PRV_SPAM_MODELS. */
            bool switched = false;
            uint8_t was = 0;
            {
                const uint32_t h = addr_hash(addr);
                bool known = false;
                for (uint8_t k = 0; k < s->pair_n_addrs; k++) {
                    if (s->pair_addr_h[k] == h) {
                        if (s->pair_addr_code[k] != code &&
                            h_us >= s->pair_addr_us[k] &&
                            h_us - s->pair_addr_us[k] <= PRV_SPAM_WINDOW_US) {
                            switched = true;
                            was = s->pair_addr_code[k];
                            hint_note(s, rssi, t_us);
                        }
                        s->pair_addr_code[k] = code;
                        /* The running rate is kept only from the lens's own
                         * scan: see pair_addr_prev for what thinning does to
                         * it. While only overhearing, the count below is
                         * what is judged. */
                        if (hear_full && h_us > s->pair_addr_us[k]) {
                            const uint64_t dt = h_us - s->pair_addr_us[k];
                            /* tenths per second, capped at fifty a second */
                            uint32_t inst = (dt < 20000ull) ? 500u
                                          : (uint32_t)(10000000ull / dt);
                            s->pair_addr_rate[k] =
                                (uint16_t)((s->pair_addr_rate[k] * 7u + inst) / 8u);
                        }
                        s->pair_addr_us[k] = h_us;
                        /* Counted over the window the rate is judged on.
                         * A lifetime count compared against a 4 s rate put
                         * one pair of earbuds over the line in 20 s. */
                        if (h_us < s->pair_addr_win_us[k] ||
                            h_us - s->pair_addr_win_us[k] > PRV_SPAM_WINDOW_US) {
                            /* The window that just closed, kept only if this
                             * one follows straight on from it. */
                            s->pair_addr_prev[k] =
                                (h_us >= s->pair_addr_win_us[k] &&
                                 h_us - s->pair_addr_win_us[k] <=
                                     2ull * PRV_SPAM_WINDOW_US)
                                    ? s->pair_addr_cnt[k] : 0u;
                            s->pair_addr_win_us[k] = h_us;
                            s->pair_addr_cnt[k] = 0;
                        }
                        if (s->pair_addr_cnt[k] < 0xFFFFu) {
                            s->pair_addr_cnt[k]++;
                        }
                        known = true;
                        break;
                    }
                }
                if (!known) {
                    if (s->pair_n_addrs < PRV_PAIR_ADDR_SLOTS) {
                        s->pair_addr_cnt[s->pair_n_addrs] = 1;
                        s->pair_addr_prev[s->pair_n_addrs] = 0;
                        s->pair_addr_h[s->pair_n_addrs] = h;
                        s->pair_addr_us[s->pair_n_addrs] = h_us;
                        s->pair_addr_first_us[s->pair_n_addrs] = h_us;
                        s->pair_addr_win_us[s->pair_n_addrs] = h_us;
                        s->pair_addr_rate[s->pair_n_addrs] = 0;
                        s->pair_addr_code[s->pair_n_addrs] = code;
                        s->pair_n_addrs++;
                    } else {
                        /* Full is itself the finding - a spammer produces far
                         * more addresses than this holds - so evict the
                         * stalest and keep counting rather than stop. */
                        uint8_t oldest = 0;
                        for (uint8_t k = 1; k < s->pair_n_addrs; k++) {
                            if (s->pair_addr_us[k] < s->pair_addr_us[oldest]) {
                                oldest = k;
                            }
                        }
                        s->pair_addr_cnt[oldest] = 1;
                        s->pair_addr_prev[oldest] = 0;
                        s->pair_addr_h[oldest] = h;
                        s->pair_addr_us[oldest] = h_us;
                        s->pair_addr_first_us[oldest] = h_us;
                        s->pair_addr_win_us[oldest] = h_us;
                        s->pair_addr_rate[oldest] = 0;
                        s->pair_addr_code[oldest] = code;
                    }
                }
            }

            bool seen = false;
            for (uint8_t k = 0; k < s->pair_n_models; k++) {
                if (s->pair_models[k] == code) {
                    s->pair_model_us[k] = h_us;
                    if (switched) {
                        s->pair_model_odd_us[k] = h_us;
                    }
                    seen = true;
                } else if (switched && s->pair_models[k] == was) {
                    /* The model it dropped came from the same one sender. */
                    s->pair_model_odd_us[k] = h_us;
                }
            }
            if (!seen) {
                if (s->pair_n_models < (uint8_t)(sizeof(s->pair_models))) {
                    s->pair_models[s->pair_n_models] = code;
                    s->pair_model_us[s->pair_n_models] = h_us;
                    s->pair_model_odd_us[s->pair_n_models] = switched ? h_us : 0ull;
                    s->pair_n_models++;
                } else {
                    /* Full: evict the stalest. A spammer cycles through more
                     * models than this table holds, and without eviction the
                     * table would freeze on the first sixteen it ever saw and
                     * stop tracking the attack that is actually running. */
                    uint8_t oldest = 0;
                    for (uint8_t k = 1; k < s->pair_n_models; k++) {
                        if (s->pair_model_us[k] < s->pair_model_us[oldest]) {
                            oldest = k;
                        }
                    }
                    s->pair_models[oldest] = code;
                    s->pair_model_us[oldest] = h_us;
                    s->pair_model_odd_us[oldest] = switched ? h_us : 0ull;
                }
            }
        }
    }

    /* The raw advertisement first: it is the only thing a passive listener is
     * guaranteed to see, and it is where the Flipper signature lives. The name
     * is a bonus when a device volunteers one in the advertisement itself. */
    const char *colour = "";
    prv_kind_t kind = prv_classify_adv(adv, adv_len, &colour);
    if (kind == PRV_KIND_NONE) {
        const uint8_t nlen = name ? (uint8_t)strlen(name) : 0u;
        kind = prv_classify_name(name, nlen, true);
    }
    /* THE FLIPPER THAT IS BEING A KEYBOARD. In its remote-control profile
     * it advertises the ordinary HID service and the name "Control <name>":
     * neither the 0x308x service nor a name beginning "Flipper", so it was
     * not seen at all - in the one mode where it types into somebody's
     * computer. It still sends from its own PUBLIC address, and 0C:FA:22 is
     * the block registered to its maker and to nobody else.
     *
     * Public only. This lens does not otherwise go by address prefixes,
     * for the reason given at the top: a random address is whatever its
     * sender chose, and one that happens to begin with these bytes says
     * nothing. A public one is assigned. The two older blocks these units
     * shipped on belong to the chip maker and are in every product built
     * on that chip, so they are deliberately not here. */
    if (kind == PRV_KIND_NONE && addr_public && addr[0] == 0x0Cu &&
        addr[1] == 0xFAu && addr[2] == 0x22u) {
        kind = PRV_KIND_FLIPPER;
    }
    if (kind == PRV_KIND_NONE) {
        return; /* an ordinary Bluetooth device is not this lens' business */
    }
    prv_device_t *d = admit(s, addr, kind, rssi, true, t_us);
    if (!d) {
        return;
    }
    d->ble = true;
    d->kind = kind;
    d->last_us = t_us;
    d->last_listen_us = s->listen_us;
    d->sightings++;
    if (rssi > d->best_rssi) {
        d->best_rssi = rssi;
    }
    if (d->name[0] == '\0') {
        if (name && name[0]) {
            /* Printable characters only. A spamming Flipper appends random
             * bytes to its advertised name, and rendering those straight to a
             * label puts replacement glyphs on the operator's screen and makes
             * two sightings of one device look like two devices. */
            uint8_t w = 0;
            for (uint8_t r = 0; name[r] && w < PR_NAME_MAX; r++) {
                const unsigned char c = (unsigned char)name[r];
                if (c >= 0x20 && c < 0x7F) {
                    d->name[w++] = (char)c;
                }
            }
            while (w && d->name[w - 1] == ' ') {
                w--;
            }
            d->name[w] = '\0';
        }
        if (d->name[0] == '\0' && colour && colour[0]) {
            /* No name to be had passively, but the UUID told us the shell
             * colour - which is a far more useful label to hand somebody
             * looking around a room than a random address. */
            snprintf(d->name, sizeof(d->name), "%s", colour);
        }
    }
}

void prv_observe_ble(prv_state_t *s, const uint8_t addr[6], const char *name,
                     int8_t rssi, uint64_t t_us)
{
    prv_observe_ble_adv(s, addr, name, NULL, 0, rssi, t_us);
}

/* The address a Pwnagotchi transmits its advertisement from. Hardcoded in the
 * project and unchanged across the common forks - but checked as ONE of two
 * signals, never as the only one, because a constant in somebody else's source
 * is exactly the kind of thing that changes without warning. */
/* THE PINEAPPLE'S PREFIX, WHICH IS NOT HAK5'S.
 *
 * This said 00:13:37 was "assigned to Hak5 LLC". It is not: the IEEE
 * register gives it to Orient Power Home Network Ltd., and Hak5 appears in
 * none of the IEEE's four registries (checked 2026-12-03). It is the prefix
 * WiFi Pineapples are widely reported to ship with - "1337" - which makes it
 * a habit of the product and not an assignment to its maker. No Hak5
 * document states it, so this rests on field reports, and it is kept because
 * the other holder of the prefix makes powerline adapters that have not been
 * sold in years: a match is far more likely a Pineapple than one of those.
 *
 * It still sees a renamed unit that a name match never could, and it is
 * still not proof of an attack. A Pineapple on a shelf is a Pineapple on a
 * shelf, and the presence cap in this engine applies to it exactly as it
 * does to a Flipper. */
bool prv_is_hak5_oui(const uint8_t addr[6])
{
    return addr && addr[0] == 0x00 && addr[1] == 0x13 && addr[2] == 0x37;
}

/* ESPRESSIF'S OUIs - THE SIGNATURE OF A DEV BOARD PRETENDING TO BE A ROUTER.
 *
 * Nearly every cheap Wi-Fi attack tool in circulation is an ESP32 or ESP8266:
 * Marauder, the Deauther family, the evil-portal builds, the beacon spammers.
 * When any of them stands up an access point - which an evil portal must, to
 * serve its captive page - the beacon goes out from a radio whose address
 * Espressif was assigned by the IEEE. No manufactured router uses one.
 *
 * That makes an access point on one of these prefixes a genuinely strong
 * signal, and it is the one thing this engine could not see: a Marauder doing
 * a deauthentication flood is caught by Watch, doing beacon spam by Mirage -
 * but sitting there as a rogue access point it looked like any other network.
 *
 * WHAT IT IS NOT. It is not proof of an attack, and the honesty matters more
 * here than usual, because the false positives are somebody's furniture:
 * ESPHome sensors, Tasmota smart plugs, Shelly relays and a thousand hobby
 * projects are all ESP32s, and a good number of them run an access point for
 * setup. So this classifies as DEV_BOARD - "something programmable is here" -
 * and the presence cap applies exactly as it does to a Flipper. What raises
 * it is the SHAPE: a dev board running an OPEN network is the arrangement an
 * evil portal needs and a smart plug does not.
 *
 * The list is the common prefixes, not all of them - Espressif holds dozens
 * and buys more. A miss is a device this test does not fire on, which is the
 * safe direction: everything else in the engine still applies to it. */
bool prv_is_devboard_oui(const uint8_t addr[6])
{
    static const uint8_t k_espressif[][3] = {
        { 0x18, 0xFE, 0x34 }, { 0x24, 0x0A, 0xC4 }, { 0x24, 0x6F, 0x28 },
        { 0x24, 0xB2, 0xDE }, { 0x2C, 0x3A, 0xE8 }, { 0x2C, 0xF4, 0x32 },
        { 0x30, 0xAE, 0xA4 }, { 0x34, 0xAB, 0x95 }, { 0x3C, 0x61, 0x05 },
        { 0x3C, 0x71, 0xBF }, { 0x40, 0xF5, 0x20 }, { 0x48, 0x3F, 0xDA },
        { 0x4C, 0x11, 0xAE }, { 0x50, 0x02, 0x91 }, { 0x54, 0x5A, 0xA6 },
        { 0x58, 0xBF, 0x25 }, { 0x5C, 0xCF, 0x7F }, { 0x60, 0x01, 0x94 },
        { 0x68, 0x67, 0x25 }, { 0x68, 0xC6, 0x3A }, { 0x78, 0x21, 0x84 },
        { 0x7C, 0x9E, 0xBD }, { 0x7C, 0xDF, 0xA1 }, { 0x80, 0x7D, 0x3A },
        { 0x84, 0x0D, 0x8E }, { 0x84, 0xCC, 0xA8 }, { 0x8C, 0xAA, 0xB5 },
        { 0x90, 0x97, 0xD5 }, { 0x98, 0xF4, 0xAB }, { 0x9C, 0x9C, 0x1F },
        { 0xA0, 0x20, 0xA6 }, { 0xA4, 0x7B, 0x9D }, { 0xA4, 0xCF, 0x12 },
        { 0xAC, 0x67, 0xB2 }, { 0xB4, 0xE6, 0x2D }, { 0xB8, 0xF0, 0x09 },
        { 0xBC, 0xDD, 0xC2 }, { 0xC0, 0x49, 0xEF }, { 0xC4, 0x4F, 0x33 },
        { 0xC8, 0x2B, 0x96 }, { 0xC8, 0xC9, 0xA3 }, { 0xCC, 0x50, 0xE3 },
        { 0xCC, 0xDB, 0xA7 }, { 0xD4, 0xD4, 0xDA }, { 0xD8, 0xA0, 0x1D },
        { 0xDC, 0x4F, 0x22 }, { 0xE0, 0x98, 0x06 }, { 0xE8, 0x31, 0xCD },
        { 0xE8, 0xDB, 0x84 }, { 0xEC, 0xFA, 0xBC }, { 0xF0, 0x08, 0xD1 },
        { 0xF4, 0xCF, 0xA2 }, { 0xFC, 0xF5, 0xC4 },
    };
    if (!addr) {
        return false;
    }
    /* A locally-administered address is not a manufacturer's assignment at
     * all, so an OUI table says nothing about it - and every one of these
     * tools can set one. Checking anyway would produce confident matches from
     * a randomised address, which is worse than the miss. */
    if (addr[0] & 0x02) {
        return false;
    }
    for (unsigned i = 0; i < sizeof(k_espressif) / sizeof(k_espressif[0]); i++) {
        if (memcmp(addr, k_espressif[i], 3) == 0) {
            return true;
        }
    }
    return false;
}

/* AN ESP8266 RUNNING AN ACCESS POINT.
 *
 * The ESP8266 does not give its access point an address of its own: the SDK
 * takes the station address Espressif was assigned and sets the
 * locally-administered bit. A chip numbered DC:4F:22 beacons as DE:4F:22, one
 * numbered 5C:CF:7F as 5E:CF:7F. So the test above, which rightly refuses
 * made-up addresses, has never seen a single ESP8266 access point - and the
 * ESP8266 is what the whole Deauther family and most cheap evil portals are
 * built on.
 *
 * One of those derived prefixes, DE:4F:22, was matched here on its own as
 * "the documented signature of the O.MG cable". It is the access-point
 * address of every ESP8266 from that block: a Sonoff switch waiting to be
 * set up read as a cable implant, which is an accusation. See
 * prv_is_omg_ssid() for what names an O.MG now.
 *
 * A phone's hotspot draws a random locally-administered address, and one in
 * about eighty thousand of those would land on one of these prefixes. That
 * is the whole false-positive budget, and what it buys is "a dev board",
 * which is the mildest thing this engine says. */
bool prv_is_devboard_softap(const uint8_t addr[6])
{
    if (!addr || !(addr[0] & 0x02u) || (addr[0] & 0x01u)) {
        return false;
    }
    const uint8_t base[6] = { (uint8_t)(addr[0] & ~0x02u), addr[1], addr[2],
                              addr[3], addr[4], addr[5] };
    return prv_is_devboard_oui(base);
}

/* THE O.MG CABLE, BY THE ONE THING ITS MAKER PUBLISHES.
 *
 * The setup page gives the network a new cable stands up: "O.MG". The whole
 * name, as written - four bytes that are not a substring of anything likely.
 * An owner who renames it is not seen here, and is seen as an ESP8266 access
 * point by the test above, which is what can honestly be said about one. */
bool prv_is_omg_ssid(const char *ssid, uint8_t len)
{
    return ssid && len == 4u && memcmp(ssid, "O.MG", 4) == 0;
}

uint64_t prv_expiry_us(const prv_device_t *d)
{
    /* Under three sightings there is no cadence to measure - one interval
     * between two adverts is a sample of one - so the patient ceiling applies.
     * That is the right way round: the less this engine knows about how
     * talkative something is, the longer it waits before calling it gone. */
    if (!d || d->sightings < 3u || d->last_us <= d->first_us) {
        return PRV_STALE_US;
    }
    const uint64_t mean = (d->last_us - d->first_us) / (uint64_t)(d->sightings - 1u);
    uint64_t win = mean * PRV_SILENCE_MULTIPLE;
    if (win < PRV_STALE_MIN_US) {
        win = PRV_STALE_MIN_US;
    }
    if (win > PRV_STALE_US) {
        win = PRV_STALE_US;
    }
    return win;
}

void prv_listen(prv_state_t *s, uint64_t dt_us)
{
    if (s) {
        s->listen_us += dt_us;
    }
}

void prv_listen_wifi(prv_state_t *s, uint16_t visited, uint64_t dt_us)
{
    if (!s) {
        return;
    }
    visited &= (uint16_t)~1u; /* bit 0 is not a channel */
    if (!visited) {
        return; /* the receiver is off: nothing ages */
    }
    s->wifi_listen_us[0] += dt_us;
    for (unsigned ch = 1; ch < PRV_WIFI_CH; ch++) {
        if (visited & (1u << ch)) {
            s->wifi_listen_us[ch] += dt_us;
        }
    }
}

/* The clock a device ages on: the Bluetooth observer's, or the Wi-Fi
 * receiver's for the channel the thing is on. */
static uint64_t listen_clock(const prv_state_t *s, const prv_device_t *d)
{
    if (d->ble) {
        return s->listen_us;
    }
    return s->wifi_listen_us[d->channel < PRV_WIFI_CH ? d->channel : 0u];
}

/* `listen_now` is the engine's listening clock, not the wall clock. A device
 * is stale when we RECEIVED for longer than its own cadence allows without
 * hearing it - so a turn spent on another watch's band ages nothing. */
static bool stale_on_listen(const prv_device_t *d, uint64_t listen_now)
{
    if (!d || listen_now <= d->last_listen_us) {
        return false;
    }
    return (listen_now - d->last_listen_us) > prv_expiry_us(d);
}

bool prv_is_pwnagotchi_addr(const uint8_t addr[6])
{
    static const uint8_t k_pwn[6] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD };
    return addr && memcmp(addr, k_pwn, 6) == 0;
}

void prv_observe_beacon(prv_state_t *s, const uint8_t bssid[6], const char *ssid,
                        uint8_t ssid_len, bool whisper, int8_t rssi,
                        uint64_t t_us)
{
    prv_observe_beacon_ex(s, bssid, ssid, ssid_len, whisper, false, rssi, t_us);
}

void prv_observe_beacon_ex(prv_state_t *s, const uint8_t bssid[6],
                           const char *ssid, uint8_t ssid_len, bool whisper,
                           bool open_network, int8_t rssi, uint64_t t_us)
{
    prv_observe_beacon_on(s, bssid, ssid, ssid_len, whisper, open_network, 0, rssi, t_us);
}

void prv_observe_beacon_on(prv_state_t *s, const uint8_t bssid[6],
                           const char *ssid, uint8_t ssid_len, bool whisper,
                           bool open_network, uint8_t channel, int8_t rssi,
                           uint64_t t_us)
{
    if (!s || !bssid) {
        return;
    }
    note_time(s, t_us);

    prv_kind_t kind = PRV_KIND_NONE;
    /* THE PWNAGOTCHI TEST, AND WHY IT IS NOT A NAME MATCH.
     *
     * A Pwnagotchi advertisement is a beacon with NO SSID carrying a chunked
     * JSON payload in information elements 222 and 224-226, sent from
     * de:ad:be:ef:de:ad. Matching on the word "pwnagotchi" in an SSID - which
     * is what this lens did first - could never have worked, because there is
     * no SSID in the frame at all. Either signal is sufficient; the radio
     * lifts the unit's own name out of the payload so it can be shown. */
    if (whisper || prv_is_pwnagotchi_addr(bssid)) {
        kind = PRV_KIND_PWNAGOTCHI;
    } else if (prv_is_hak5_oui(bssid)) {
        /* Checked BEFORE the name, so renaming the network does not hide the
         * hardware. The name is still lifted below and shown. */
        kind = PRV_KIND_PINEAPPLE;
    } else if (ssid && ssid_len) {
        kind = prv_classify_name(ssid, ssid_len, false);
    }

    /* THE DEV BOARD RUNNING AN ACCESS POINT.
     *
     * Checked after the name, so a board that announces itself keeps the more
     * specific classification. An Espressif radio beaconing is a programmable
     * device, not a manufactured router - but it is also every ESPHome sensor
     * and Tasmota plug in the building, so on its own it is only DEV_BOARD.
     *
     * OPEN is what changes it. An evil portal must be joinable without a key,
     * because its whole purpose is to get a stranger's browser onto a page it
     * serves; a smart plug that has finished being set up has no reason to be.
     * A dev board offering an open network is the shape of a captive portal,
     * and that earns the classification the name-matching path gives a board
     * that admits what it is. */
    if (kind == PRV_KIND_NONE && prv_is_omg_ssid(ssid, ssid_len)) {
        /* Checked before the dev-board tests: it is the more specific
         * claim. */
        kind = PRV_KIND_IMPLANT;
    }

    if (kind == PRV_KIND_NONE &&
        (prv_is_devboard_oui(bssid) || prv_is_devboard_softap(bssid))) {
        kind = open_network ? PRV_KIND_ROGUE_AP : PRV_KIND_DEV_BOARD;
    }

    if (kind == PRV_KIND_NONE) {
        return;
    }
    prv_device_t *d = admit(s, bssid, kind, rssi, false, t_us);
    if (!d) {
        return;
    }
    d->ble = false;
    d->kind = kind;
    d->last_us = t_us;
    /* A Pwnagotchi is on whichever channel it has hopped to: no one channel's
     * clock is its clock. */
    d->channel = (kind == PRV_KIND_PWNAGOTCHI || channel >= PRV_WIFI_CH) ? 0u : channel;
    d->last_listen_us = listen_clock(s, d);
    d->sightings++;
    if (rssi > d->best_rssi) {
        d->best_rssi = rssi;
    }
    if (d->name[0] == '\0' && ssid && ssid_len) {
        const uint8_t n = ssid_len > PR_NAME_MAX ? PR_NAME_MAX : ssid_len;
        char tmp[PR_NAME_MAX + 1];
        memcpy(tmp, ssid, n);
        tmp[n] = '\0';
        if (name_is_sane(tmp)) {
            snprintf(d->name, sizeof(d->name), "%s", tmp);
        }
    }
}

/* ---- scoring --------------------------------------------------------- */

static uint8_t kind_weight(prv_kind_t k)
{
    switch (k) {
    case PRV_KIND_FLIPPER:       return 40;
    /* Above the rogue access point and below the purpose-built appliances. A
     * cable with a radio in it is a serious thing to find, and the address it
     * is recognised by is one anything could have set - so it does not
     * outrank hardware that announced itself. */
    case PRV_KIND_IMPLANT:       return 36;
    case PRV_KIND_PINEAPPLE:     return 38;
    /* Between the deauther board and the plain dev board, deliberately. An
     * open network from an Espressif radio is the shape of a captive portal
     * and is a much stronger signal than "an ESP32 exists here" - but it is
     * still inference from a shape, not a name the firmware admitted to, so
     * it does not outrank the boards that say what they are. */
    case PRV_KIND_ROGUE_AP:      return 32;
    case PRV_KIND_PWNAGOTCHI:    return 36;
    case PRV_KIND_DEAUTHER:      return 34;
    case PRV_KIND_SERIAL_BRIDGE: return 18;
    case PRV_KIND_DEV_BOARD:     return 12;
    default:                     return 0;
    }
}

/* A flood holds for a while after its last advertisement (PRV_FLOOD_HOLD_US),
 * on the hearing clock. */
static bool flood_holding(const prv_state_t *s, uint64_t h_now)
{
    return s->coh_flood_us && h_now >= s->coh_flood_us &&
           (h_now - s->coh_flood_us) < PRV_FLOOD_HOLD_US;
}

/* FLOOD DEBRIS IS NOT A DEVICE.
 *
 * A rotation flood advertises whatever names its author chose, and one
 * of the four measured here was "Flipper". Aggregated by name, that
 * became a confident "Flipper Zero present, 245 addresses" - an
 * identification manufactured by the attack itself, while the
 * operator's real Flipper was not advertising at all. A genuine
 * device does not wear two hundred addresses.
 *
 * Asked only while a flood is in view, and by both the count and the list:
 * one rule, so the two cannot disagree. */
static bool flood_debris(const prv_device_t *d)
{
    return d->addresses >= PRV_COHERE_NAMES &&
           (uint32_t)d->sightings * PRV_STEADY_DEN <
               (uint32_t)d->addresses * PRV_STEADY_NUM;
}

/* MEASURED FIRST, BECAUSE IT CHANGES WHAT THE NAMES MEAN.
 *
 * find_tools() identifies hardware by announced name, and during
 * a rotation flood those names belong to the attacker. So whether a flood
 * is in view has to be known before any identification is trusted, not
 * after - which is where this test originally sat. */
typedef struct {
    const prv_state_t *s;
    uint64_t now_us;   /* the wall clock: how long ago it was heard */
    uint64_t h_now;    /* time HEARD: what the spam windows run on  */
    bool flood;        /* one radio is wearing many addresses       */
    prv_one_radio_t one; /* is it one now, and at what level        */
} prv_look_t;

static prv_look_t look_at(const prv_state_t *s, uint64_t now_us)
{
    prv_look_t l = { .s = s, .now_us = now_us };
    /* The spam windows are read on the clock they were written on: time
     * heard, not wall time. See PRV_HEAR_FULL. Device ages below stay on
     * the wall clock - how long ago something was heard is a wall fact. */
    l.h_now = prv_heard_at(s, now_us);
    l.one = find_one_radio(s, l.h_now);
    l.flood = flood_holding(s, l.h_now);
    return l;
}

/* Is this moment, on the hearing clock, still inside the spam window? */
static bool in_spam_window(const prv_look_t *l, uint64_t h_us)
{
    return l->h_now >= h_us && l->h_now - h_us <= PRV_SPAM_WINDOW_US;
}

/* ---- which tools are here ---- */

/* Count KINDS, and separately how many addresses they were heard from.
 * Reporting the address count as a device count is what put twenty-four
 * Flippers on the screen. */
static void count_kind(const prv_device_t *d, prv_verdict_t *out)
{
    out->n_devices++;
    out->n_addresses = (uint16_t)(out->n_addresses + d->addresses);
    if (d->kind == PRV_KIND_FLIPPER) {
        out->n_flipper++;
    }
    if (d->kind == PRV_KIND_PWNAGOTCHI) {
        out->n_pwnagotchi++;
    }
    if (!d->ble) {
        out->n_wifi_tools++;
    }
}

static void name_worst(const prv_look_t *l, const prv_device_t *d,
                       prv_verdict_t *out)
{
    out->worst_kind = d->kind;
    memcpy(out->worst_addr, d->addr, 6);
    snprintf(out->worst_name, sizeof(out->worst_name), "%s", d->name);
    out->worst_rssi = d->best_rssi;
    out->worst_addresses = d->addresses;
    out->worst_age_s = (uint32_t)((l->now_us > d->last_us)
                                      ? (l->now_us - d->last_us) / 1000000ull
                                      : 0ull);
}

/* Every tool still in the room. Returns the weight of the most capable. */
static uint8_t find_tools(const prv_look_t *l, prv_verdict_t *out)
{
    uint8_t best = 0;
    bool kind_seen[PRV_KIND_COUNT];
    memset(kind_seen, 0, sizeof(kind_seen));
    for (unsigned i = 0; i < l->s->n; i++) {
        const prv_device_t *d = &l->s->dev[i];
        if (!d->in_use) {
            continue;
        }
        /* AND STILL HERE. The list below this one has always dropped hardware
         * that stopped transmitting; this loop did not, so switching a Flipper
         * off left the count saying 1 above a list showing nothing. A screen
         * that contradicts itself is worse than either half alone - the
         * operator has to decide which line to believe, and there is no way
         * for them to tell. One staleness rule, applied in both places. */
        if (stale_on_listen(d, listen_clock(l->s, d))) {
            continue;
        }
        if (l->flood && flood_debris(d)) {
            continue;
        }
        if (d->kind < PRV_KIND_COUNT && !kind_seen[d->kind]) {
            kind_seen[d->kind] = true;
            count_kind(d, out);
        }
        const uint8_t w = kind_weight(d->kind);
        if (w > best) {
            best = w;
            name_worst(l, d, out);
        }
    }
    /* Give the headline the steadiest name for that kind rather than whichever
     * address happened to be loudest - see prv_device_at.
     *
     * ASKED WITH THE CLOCK. Without one that lookup suppresses nothing, so
     * the loop above left the flood's rows out of the count and this put one
     * of them straight back as the name: a real deauther board on Wi-Fi,
     * correctly found, was announced as "deauth-gift-00" at an address that
     * did not exist a second later. What is left out of the count is left
     * out of the headline. */
    if (out->worst_kind != PRV_KIND_NONE) {
        prv_device_t top;
        if (prv_device_at_now(l->s, 0, l->now_us, &top) &&
            top.kind == out->worst_kind) {
            snprintf(out->worst_name, sizeof(out->worst_name), "%s", top.name);
            memcpy(out->worst_addr, top.addr, 6);
            out->worst_rssi = top.best_rssi;
        }
    }
    return best;
}

/* ---- what is being sent ---- */

/* The advertisement flood. A Flipper running BLE spam produces a burst of
 * addresses nobody has heard before, which no room does once it has been
 * listened to, however full - see PRV_KNOWN_BITS. Taken as the peak
 * second so a short burst is not averaged away. */
static void measure_rate(const prv_look_t *l, prv_verdict_t *out)
{
    /* ONLY SLOTS STILL INSIDE THE WINDOW. The ring clears the slot it moves
     * into, and it only moves when an advertisement arrives - so when BLE
     * goes quiet the rest of the ring keeps whatever filled it. Read
     * without this check, one burst latched a spam alarm permanently. */
    const uint32_t now_sec = (uint32_t)(l->h_now / 1000000ull);
    for (unsigned i = 0; i < 8; i++) {
        if (l->s->adv_distinct[i] == 0u || l->s->adv_slot_sec[i] > now_sec) {
            continue; /* never used, or a clock that went backwards */
        }
        if (now_sec - l->s->adv_slot_sec[i] >= 8u) {
            continue; /* older than the ring is wide */
        }
        if (l->s->adv_distinct[i] > out->peak_new_per_s) {
            out->peak_new_per_s = l->s->adv_distinct[i];
        }
    }
}

/* How many different products are being announced. Count only what is still
 * INSIDE the window: expiring per model rather than clearing the table is
 * what stops the reading oscillating. */
static void count_models(const prv_look_t *l, prv_verdict_t *out)
{
    for (uint8_t k = 0; k < l->s->pair_n_models; k++) {
        if (in_spam_window(l, l->s->pair_model_us[k])) {
            out->pair_models++;
        }
    }
}

/* First heard inside the window, this turn, and DROPPED: quiet for a second.
 * See PRV_CHURN_QUIET_US. */
static bool addr_dropped(const prv_look_t *l, uint8_t k)
{
    const prv_state_t *s = l->s;
    return s->pair_addr_h[k] && in_spam_window(l, s->pair_addr_first_us[k]) &&
           s->pair_addr_first_us[k] >= s->pair_floor_us &&
           l->h_now >= s->pair_addr_us[k] &&
           l->h_now - s->pair_addr_us[k] >= PRV_CHURN_QUIET_US;
}

/* How many different addresses carried those payloads, expiring the same way.
 * This is the half that sees single-payload spam.
 *
 * FRESH addresses only: ones first heard inside the window. Real
 * accessories keep an address for minutes, so after the first few
 * seconds a crowded office contributes none; a spammer draws a new
 * one per advertisement and contributes all of them. Sixteen
 * phones in an office read as address-churn spam before this.
 *
 * ...and heard only a few times since: a churned address is used
 * once or twice and dropped, a device keeps sending from its own.
 * (At the engine's start every device in a cafe is first heard at
 * once; this is what keeps that from reading as churn.) */
static void count_churn(const prv_look_t *l, prv_verdict_t *out)
{
    for (uint8_t k = 0; k < l->s->pair_n_addrs; k++) {
        if (addr_dropped(l, k) && l->s->pair_addr_cnt[k] <= 3u) {
            out->pair_addrs++;
        }
    }
}

/* WHICH MODELS CAME FROM A SENDER NO ACCESSORY BEHAVES LIKE - see
 * PRV_SPAM_MODELS. One bit per code, so a model both switched to
 * and sent from a thrown-away address is still one model. */
static void count_fakes(const prv_look_t *l, prv_verdict_t *out)
{
    const prv_state_t *s = l->s;
    uint8_t odd[32];
    memset(odd, 0, sizeof(odd));
    for (uint8_t k = 0; k < s->pair_n_models; k++) {
        if (s->pair_model_odd_us[k] && in_spam_window(l, s->pair_model_odd_us[k])) {
            odd[s->pair_models[k] >> 3] |= (uint8_t)(1u << (s->pair_models[k] & 7u));
        }
    }
    for (uint8_t k = 0; k < s->pair_n_addrs; k++) {
        /* For the model it carried, how LONG it was used is the test,
         * not how often: a tool that holds each address for a third of
         * a second is heard on it a dozen times. */
        if (addr_dropped(l, k) && s->pair_addr_us[k] >= s->pair_addr_first_us[k] &&
            s->pair_addr_us[k] - s->pair_addr_first_us[k] <= PRV_CHURN_QUIET_US) {
            odd[s->pair_addr_code[k] >> 3] |=
                (uint8_t)(1u << (s->pair_addr_code[k] & 7u));
        }
    }
    for (unsigned b = 0; b < sizeof(odd) * 8u; b++) {
        if (odd[b >> 3] & (1u << (b & 7u))) {
            out->pair_fakes++;
        }
    }
}

/* How many pairing prompts in the window, whoever sent them. */
static void count_prompts(const prv_look_t *l, prv_verdict_t *out)
{
    const uint32_t now_sec = (uint32_t)(l->h_now / 1000000ull);
    const uint32_t win_s = (uint32_t)(PRV_SPAM_WINDOW_US / 1000000ull);
    for (uint8_t k = 0; k < 8; k++) {
        if (l->s->pair_adv_cnt[k] == 0 || l->s->pair_adv_sec[k] > now_sec) {
            continue;
        }
        if (now_sec - l->s->pair_adv_sec[k] < win_s) {
            out->pair_advs += l->s->pair_adv_cnt[k];
        }
    }
}

/* One address's rate, expressed over the window the threshold names. */
static uint32_t address_rate(const prv_look_t *l, uint16_t hear_permil, uint8_t k)
{
    const prv_state_t *s = l->s;
    if (hear_permil >= PRV_HEAR_FULL) {
        return ((uint32_t)s->pair_addr_rate[k] *
                (uint32_t)(PRV_SPAM_WINDOW_US / 1000000ull)) / 10u;
    }
    /* Only overhearing: the count, slid across this window and the one before
     * it. See pair_addr_prev. */
    const uint64_t age = (l->h_now >= s->pair_addr_win_us[k])
                             ? l->h_now - s->pair_addr_win_us[k] : 0ull;
    if (age < PRV_SPAM_WINDOW_US) {
        return s->pair_addr_cnt[k] +
               (uint32_t)(((uint64_t)s->pair_addr_prev[k] *
                           (PRV_SPAM_WINDOW_US - age)) / PRV_SPAM_WINDOW_US);
    }
    if (age < 2ull * PRV_SPAM_WINDOW_US) {
        return (uint32_t)(((uint64_t)s->pair_addr_cnt[k] *
                           (2ull * PRV_SPAM_WINDOW_US - age)) / PRV_SPAM_WINDOW_US);
    }
    return 0;
}

/* The busiest single address inside the window. */
static void find_busiest(const prv_look_t *l, prv_verdict_t *out)
{
    for (uint8_t k = 0; k < l->s->pair_n_addrs; k++) {
        if (!in_spam_window(l, l->s->pair_addr_us[k])) {
            continue;
        }
        const uint32_t per_win = address_rate(l, out->hear_permil, k);
        if (per_win > out->pair_worst_addr) {
            out->pair_worst_addr = (uint16_t)(per_win > 0xFFFFu ? 0xFFFFu : per_win);
        }
    }
}

/* THREE SHAPES, AND ANY OF THEM COUNTS. Diversity of payload catches the tools
 * that cycle payloads. Diversity of address catches the ones that hammer a
 * single payload, which the first test scores as one model and would otherwise
 * miss entirely. The third is one address hammering, because an iOS-targeted
 * flood varies neither of the first two and was scored QUIET while raising
 * dialogs 22 times a second. */
static bool is_pair_spam(const prv_verdict_t *out)
{
    return out->pair_advs >= PRV_SPAM_ADVS &&
           (out->pair_fakes >= PRV_SPAM_MODELS ||
            out->pair_addrs >= PRV_SPAM_ADDRS ||
            out->pair_worst_addr >= PRV_SPAM_PAIR_RATE);
}

/* ---- what that is worth ---- */

static uint32_t at_least(uint32_t score, uint32_t low)
{
    return score < low ? low : score;
}

/* The tools themselves: the most capable one, and a little for company. */
static uint32_t score_presence(uint8_t best, prv_verdict_t *out)
{
    uint32_t score = best;
    if (out->n_devices > 1) {
        score += 6u * (out->n_devices > 3u ? 3u : (out->n_devices - 1u));
    }
    if (best) {
        out->families |= PRV_FAM_PRESENT;
    }
    if (best >= 34u) {
        out->families |= PRV_FAM_CAPABLE;
    }
    out->presence_score = (uint8_t)(score > PRV_CAP_PRESENCE_ONLY
                                        ? PRV_CAP_PRESENCE_ONLY : score);
    return score;
}

/* ACTIVE is the only family that justifies raising a voice, because it is the
 * only one that is about something being DONE. The three below set it. */

/* The specific one, and the better evidence: a room does not contain
 * six different models of headphone all announcing themselves twenty
 * times in four seconds. */
static uint32_t score_pair_spam(uint32_t score, prv_verdict_t *out)
{
    out->notes |= PRV_NOTE_PAIR_SPAM;
    out->families |= PRV_FAM_ACTIVE;
    return at_least(score, 70u);
}

/* AN ADVERTISEMENT FLOOD IS THE BAND, NOT A CONTRIBUTION TO IT.
 *
 * The first version simply added points, and that was wrong for the
 * exact case this family exists to catch: spam advertisers carry junk
 * names, so nothing is IDENTIFIED, so `best` is zero and a genuine
 * flood scored 30 - the same as noticing a dev board on a desk.
 *
 * ACTIVE means something is being run. That is the finding, whether
 * or not the source could be named, so it sets the floor of its own
 * band rather than nudging a total that had nothing else in it. */
static uint32_t score_flood(uint32_t score, prv_verdict_t *out)
{
    out->notes |= PRV_NOTE_SPAM;
    out->families |= PRV_FAM_ACTIVE;
    return at_least(score + 30u, 60u);
}

/* ---- one radio wearing many addresses ----------------------------
 *
 * The payload-independent test. It is deliberately evaluated LAST and on
 * its own terms: it does not need a pairing payload, a known model code,
 * or a recognisable name, so it is the only one of these that can see a
 * flood nobody has catalogued yet.
 *
 * Measured against a real name-rotation flood the other two scored it
 * CAPABLE - "a tool is present" - while 244 addresses at one signal level
 * sat in plain view. */
static uint32_t score_one_radio(const prv_look_t *l, uint32_t score,
                                prv_verdict_t *out)
{
    out->cohere_addrs = (uint8_t)(l->one.n > 255u ? 255u : l->one.n);
    out->cohere_names = (uint8_t)cohere_live_names(l->s, l->h_now);
    out->cohere_rssi = l->one.rssi;
    if (!l->one.found) {
        /* Busy enough to look like a flood, too spread out to be one.
         * Said out loud rather than dropped: refusing to answer is a
         * different statement from finding nothing. */
        if (l->one.n >= PRV_COHERE_ADDRS) {
            out->notes |= PRV_NOTE_CROWDED;
        }
        return score;
    }

    out->notes |= PRV_NOTE_COHERENT;
    /* Every name in view is now the attacker's to choose. */
    out->notes |= PRV_NOTE_NAMES_FORGED;
    out->families |= PRV_FAM_ONE_RADIO | PRV_FAM_ACTIVE;
    score = at_least(score, 66u);
    /* Several names from one radio is the second half of the same
     * observation, and it is what separates a rotation flood from a
     * single device that merely re-randomises often.
     *
     * THE WINDOWED COUNT, NOT THE RAW TABLE - and this one is
     * defensive rather than a bug that was reaching anybody.
     *
     * The name table is a six-second window compacted only on the
     * write path, which is what the note at coh_fresh() warns
     * about. But cohere_expire() runs at the TOP of cohere_note(),
     * for every advertisement, so the raw count only goes stale when
     * BLE falls completely silent - and then the enclosing COHERENT
     * branch does not run either, because its address count is
     * windowed on read. I could not construct an input where the two
     * counts differ here.
     *
     * It is still worth using the windowed one. out->cohere_names is
     * cohere_live_names(s, now_us) from a few statements earlier, so
     * this makes the note and the number printed beside it
     * structurally incapable of disagreeing, and it removes a trap
     * for whoever next changes when cohere_note() is called. */
    /* ...and only when that radio is most of the room. The names are not kept
     * per address, so in a crowd they are the crowd's. */
    if (l->one.whole_room && out->cohere_names >= PRV_COHERE_NAMES) {
        out->notes |= PRV_NOTE_MANY_NAMES;
        score = at_least(score, 74u);
    }
    return score;
}

/* THE VERDICT: which tools are here, whether anything is being done with them,
 * and what the two are worth together. */
void prv_evaluate(const prv_state_t *s, uint64_t now_us, prv_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    /* Two things this receiver is structurally deaf to, stated on every single
     * verdict rather than in a footnote. */
    out->notes = PRV_NOTE_BREDR_BLIND | PRV_NOTE_SUBGHZ_BLIND;
    out->band = PRV_BAND_QUIET;
    out->headline = "Nothing announced itself to this receiver.";
    if (!s) {
        return;
    }
    if (s->full) {
        out->notes |= PRV_NOTE_FULL;
    }
    out->hear_permil = hear_rate(s);

    const prv_look_t look = look_at(s, now_us);
    const uint8_t best = find_tools(&look, out);
    measure_rate(&look, out);
    count_models(&look, out);
    count_churn(&look, out);
    count_fakes(&look, out);
    count_prompts(&look, out);
    find_busiest(&look, out);
    const bool pair_spam = is_pair_spam(out);
    const bool rate_flood = out->peak_new_per_s >= 60u;

    /* THE EARLY EXIT THAT MADE THE LENS BLIND.
     *
     * Three ways to be interesting, and a flood that satisfies none of them
     * left through this door before anything else could look at it: no device
     * NAMED (the names are junk, or the flood's debris has just been
     * discarded), under sixty advertisements a second (a steady eight-a-second
     * rotation is not), and no pairing payload (a name-rotation flood carries
     * none). That is exactly the attack measured on hardware, and it was
     * returned as "nothing announced itself to this receiver" while 244
     * addresses were in view.
     *
     * The coherence test is a fourth way, and it has to be consulted HERE. */
    if (out->n_devices == 0 && !rate_flood && !pair_spam && !look.flood) {
        return;
    }

    uint32_t score = score_presence(best, out);
    if (pair_spam) {
        score = score_pair_spam(score, out);
    }
    if (rate_flood) {
        score = score_flood(score, out);
    }
    score = score_one_radio(&look, score, out);
    if (score > 100u) {
        score = 100u;
    }
    out->raw_score = (uint8_t)score;

    /* PRESENCE ALONE IS CAPPED. Owning a tool is not an offence, and a lens
     * that alarms at the sight of one teaches its operator to ignore it. */
    if (!(out->families & PRV_FAM_ACTIVE) && score > PRV_CAP_PRESENCE_ONLY) {
        score = PRV_CAP_PRESENCE_ONLY;
    }
    out->score = (uint8_t)score;
    out->band = band_of(out->score);
    out->headline = prv_band_advice(out->band);
}

/* One entry per KIND, aggregated across every address it was heard from.
 *
 * The table underneath is still per-address, because that is what arrives and
 * because counting distinct addresses is itself worth reporting. What the
 * operator sees is hardware.
 *
 * The name shown is the one from the MOST-HEARD address, which picks the right
 * one for free: a device's genuine advertisement repeats steadily while each
 * spoofed spam address appears once or twice. That is how "R3ghon" survives a
 * flood of "Flipper" plus random bytes. */
bool prv_device_at(const prv_state_t *s, unsigned index, prv_device_t *out)
{
    return prv_device_at_now(s, index, 0, out);
}

bool prv_device_at_now(const prv_state_t *s, unsigned index, uint64_t now_us,
                       prv_device_t *out)
{
    if (!s || !out) {
        return false;
    }
    /* Walk kinds in capability order so the list leads with the most capable
     * thing present, and pick out the index-th kind that is actually here. */
    unsigned seen_kinds = 0;
    /* The flood latch is stamped on the hearing clock. Zero stays zero: a
     * caller with no clock to offer suppresses nothing, as before. */
    const uint64_t h_now = now_us ? prv_heard_at(s, now_us) : 0ull;
    for (int rank = PRV_KIND_COUNT - 1; rank > PRV_KIND_NONE; rank--) {
        bool present = false;
        prv_device_t agg;
        memset(&agg, 0, sizeof(agg));
        agg.best_rssi = -128;
        uint32_t best_sightings = 0;

        for (unsigned i = 0; i < s->n; i++) {
            const prv_device_t *d = &s->dev[i];
            if (!d->in_use || (int)d->kind != rank) {
                continue;
            }
            /* The list must agree with the count above it: a device the
             * verdict has dropped as stale cannot still have a row. */
            if (stale_on_listen(d, listen_clock(s, d))) {
                continue;
            }
            /* ...and neither can one the verdict discarded as flood debris.
             *
             * Measured on hardware: "hardware identified 0" sat three rows
             * above "Flipper Zero  215 addr". A screen that contradicts
             * itself is worse than either half alone, because the operator
             * has to decide which line to believe and nothing tells them
             * which. One suppression rule, applied in both places - exactly
             * as the staleness rule above already is. */
            if (flood_holding(s, h_now) && flood_debris(d)) {
                continue;
            }
            present = true;
            agg.kind = d->kind;
            /* SUM the counts rather than counting entries. admit() already
             * folds a kind's rotating addresses into one entry, so counting
             * entries here would report 1 for a device that has been heard
             * from thirty addresses - aggregating twice loses the very number
             * this field exists to carry. */
            agg.addresses = (uint16_t)(agg.addresses + d->addresses);
            agg.sightings += d->sightings;
            agg.ble = d->ble;
            if (d->best_rssi > agg.best_rssi) {
                agg.best_rssi = d->best_rssi;
            }
            if (agg.first_us == 0 || d->first_us < agg.first_us) {
                agg.first_us = d->first_us;
            }
            if (d->last_us > agg.last_us) {
                agg.last_us = d->last_us;
            }
            /* The steadiest address supplies the name and the address shown. */
            if (d->sightings > best_sightings) {
                best_sightings = d->sightings;
                memcpy(agg.addr, d->addr, 6);
                if (d->name[0]) {
                    memcpy(agg.name, d->name, sizeof(agg.name));
                }
            }
        }
        if (!present) {
            continue;
        }
        if (seen_kinds == index) {
            agg.in_use = true;
            *out = agg;
            return true;
        }
        seen_kinds++;
    }
    return false;
}

/* ---- words ----------------------------------------------------------- */

const char *prv_kind_name(prv_kind_t k)
{
    switch (k) {
    case PRV_KIND_FLIPPER:       return "Flipper Zero";
    case PRV_KIND_PINEAPPLE:     return "rogue-AP box";
    case PRV_KIND_PWNAGOTCHI:    return "Pwnagotchi";
    case PRV_KIND_DEAUTHER:      return "deauther";
    case PRV_KIND_SERIAL_BRIDGE: return "serial bridge";
    case PRV_KIND_IMPLANT:       return "cable implant";
    case PRV_KIND_ROGUE_AP:      return "open dev AP";
    case PRV_KIND_DEV_BOARD:     return "dev board";
    case PRV_KIND_NONE:
    default:                     return "--";
    }
}

const char *prv_kind_note(prv_kind_t k)
{
    switch (k) {
    case PRV_KIND_FLIPPER:
        return "Sub-GHz, NFC, IR unheard";
    case PRV_KIND_PINEAPPLE:
        return "purpose-built rogue AP";
    case PRV_KIND_PWNAGOTCHI:
        return "collects handshakes";
    case PRV_KIND_DEAUTHER:
        return "named for its attack";
    case PRV_KIND_SERIAL_BRIDGE:
        return "serial radio; doorbells";
    case PRV_KIND_IMPLANT:
        return "cable with a keyboard";
    case PRV_KIND_ROGUE_AP:
        return "dev board, portal shape";
    case PRV_KIND_DEV_BOARD:
        return "a dev board, often fine";
    case PRV_KIND_NONE:
    default:
        return "";
    }
}

const char *prv_band_name(prv_band_t b)
{
    switch (b) {
    case PRV_BAND_QUIET:   return "QUIET";
    case PRV_BAND_NOTED:   return "NOTED";
    case PRV_BAND_CAPABLE: return "CAPABLE";
    case PRV_BAND_ACTIVE:  return "IN USE";
    default:               return "?";
    }
}

const char *prv_band_advice(prv_band_t b)
{
    switch (b) {
    case PRV_BAND_QUIET:
        return "Nothing announced itself to this receiver.";
    case PRV_BAND_NOTED:
        return "Ordinary hardware in view. Owning a tool is not an offence.";
    case PRV_BAND_CAPABLE:
        return "Capable hardware is present. Nothing says it is being used.";
    case PRV_BAND_ACTIVE:
        return "Advertisement flooding in progress. Something is being run.";
    default:
        return "";
    }
}
