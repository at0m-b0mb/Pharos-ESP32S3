#include "pharos_range.h"

#include <string.h>

/* Deterministic PRNG: xorshift32. Reproducibility is the point - a scenario
 * must play identically from the same seed so a lesson can be paused,
 * rewound, and asserted in a test. */
static uint32_t xs(pr_range_t *r)
{
    uint32_t x = r->rng ? r->rng : 0x1234567u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->rng = x;
    return x;
}

static int8_t jitter(pr_range_t *r, int8_t base, int8_t spread)
{
    if (spread <= 0) {
        return base;
    }
    const int delta = (int)(xs(r) % (uint32_t)(2 * spread + 1)) - spread;
    int v = base + delta;
    if (v > 0) v = 0;
    if (v < -110) v = -110;
    return (int8_t)v;
}

static void set_mac(uint8_t m[6], uint8_t a, uint8_t b, uint8_t c, uint8_t d,
                    uint8_t e, uint8_t f)
{
    m[0] = a; m[1] = b; m[2] = c; m[3] = d; m[4] = e; m[5] = f;
}

/* THE EVIL TWIN AT FULL INTENSITY KEEPS ITS FACTORY ADDRESS.
 *
 * The drill's copy sits on a made-up (locally administered) address, which
 * is the one thing about it a detector can read off the address alone -
 * and the one thing the cheapest rogue access point does not do: a
 * development board flashed with a captive-portal sketch beacons from the
 * address it left the factory with, under some maker's prefix. A drill
 * that only ever shows the made-up address proves the detector against
 * the easy half. Pushed all the way, the scenario sends the very same
 * frames from a maker-issued address of a different maker than the real
 * access point's. Everything below full intensity is the drill it always
 * was, frame for frame. */
#define TWIN_MAKER_ADDRESS 1000u

void pr_range_init(pr_range_t *r, const pr_config_t *cfg)
{
    if (!r || !cfg) {
        return;
    }
    memset(r, 0, sizeof(*r));
    r->cfg = *cfg;
    r->rng = cfg->seed ? cfg->seed : 0xC0FFEEu;
    r->t_us = 1000000ull; /* start at 1 s, clear of any bucket epoch */

    /* A believable estate: one real AP, a twin on a software address, a
     * victim client, an attacker, and a chatty phone. */
    set_mac(r->ap_bssid,   0xAC, 0x22, 0x0B, 0x10, 0x20, 0x30);
    set_mac(r->twin_bssid, 0x02, 0xDE, 0xAD, 0xBE, 0xEF, 0x01); /* locally admin */
    if (cfg->scenario == PR_SCENARIO_EVIL_TWIN && cfg->intensity >= TWIN_MAKER_ADDRESS) {
        /* The same copy on the address its radio was built with. */
        set_mac(r->twin_bssid, 0x24, 0x0A, 0xC4, 0x10, 0x20, 0x31);
    }
    if (cfg->scenario == PR_SCENARIO_HS_GRAB || cfg->scenario == PR_SCENARIO_PMKID) {
        /* THE TWO HANDSHAKE DRILLS HAVE NETWORKS OF THEIR OWN.
         *
         * They are played against a network with no management-frame
         * protection, because that is the network both attacks work on, and
         * their beacons say so. But they said it from the estate's address
         * - the one the calm, roaming, twin, flood and bait drills beacon
         * as a PROTECTED network. Harvest believes a network's protection
         * for ten minutes, and rightly discounts a forced rejoin on a
         * network that showed it: so the handshake grab, played inside ten
         * minutes of any of those five, was held at SUSPECTED and never
         * called, on a device that calls it in seconds from a cold start.
         * Somebody trying the drills one after another saw a detector that
         * did not work.
         *
         * One address cannot be both networks. These are the unprotected
         * ones, and they get their own. */
        set_mac(r->ap_bssid, 0xAC, 0x22, 0x0B, 0x10, 0x21, 0x30);
    }
    set_mac(r->victim,     0x3C, 0x71, 0xBF, 0xAA, 0xBB, 0xCC);
    set_mac(r->attacker,   0x02, 0x66, 0x6E, 0x00, 0x00, 0x99);
    set_mac(r->phone,      0x9A, 0x11, 0x22, 0x33, 0x44, 0x55); /* randomised */

    /* The access point has been up for a while, so its counter is well into
     * its range; the attacker's tool has just started and its own counter is
     * near zero. That gap is not a detail - it is precisely what the Watch
     * engine's order test reads, and it is what a real capture looks like. */
    r->ap_seq = 2400;
    r->atk_seq = 30;
}

bool pr_scan_hears(uint64_t t_us, uint16_t window_ms, uint16_t interval_ms)
{
    if (!window_ms || !interval_ms) {
        return false;
    }
    return (t_us % ((uint64_t)interval_ms * 1000ull)) < (uint64_t)window_ms * 1000ull;
}

/* Fill a management-frame event. Helper keeps the scenario code readable. */
static void mk_mgmt(pharos_event_t *ev, uint64_t t_us, uint8_t subtype,
                    const uint8_t *a1, const uint8_t *a2, int8_t rssi,
                    uint16_t reason, uint8_t flags)
{
    memset(ev, 0, sizeof(*ev));
    ev->t_us = t_us;
    ev->type = PHAROS_EV_DOT11;
    ev->u.dot11.type = PHAROS_FT_MGMT;
    ev->u.dot11.subtype = subtype;
    memcpy(ev->u.dot11.a1, a1, 6);
    memcpy(ev->u.dot11.a2, a2, 6);
    memcpy(ev->u.dot11.a3, a2, 6);
    ev->u.dot11.rssi = rssi;
    ev->u.dot11.channel = 6;
    ev->u.dot11.reason_or_status = reason;
    ev->u.dot11.flags = flags;
}

/* A data frame between a client and its access point. `eapol` is the
 * handshake message number, 0 for ordinary traffic. */
static void mk_data(pharos_event_t *ev, uint64_t t_us, const uint8_t *a1,
                    const uint8_t *a2, const uint8_t *bssid, int8_t rssi,
                    uint8_t eapol, uint8_t flags)
{
    memset(ev, 0, sizeof(*ev));
    ev->t_us = t_us;
    ev->type = PHAROS_EV_DOT11;
    ev->u.dot11.type = PHAROS_FT_DATA;
    memcpy(ev->u.dot11.a1, a1, 6);
    memcpy(ev->u.dot11.a2, a2, 6);
    memcpy(ev->u.dot11.a3, bssid, 6);
    ev->u.dot11.rssi = rssi;
    ev->u.dot11.channel = 6;
    ev->u.dot11.eapol = eapol;
    ev->u.dot11.flags = flags;
}

/* A network's beacon in the two handshake drills: WPA2 with a passphrase
 * and no management-frame protection, which is the network both attacks
 * work against. `which` 0 is the estate's own access point. */
static void mk_drill_beacon(pr_range_t *r, pharos_event_t *out, const uint8_t *bssid,
                            unsigned which)
{
    static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, bssid,
            jitter(r, (int8_t)(-48 - (int)which * 4), 2), 0, 0);
    /* Named for what they are, so a card raised by a drill says so in its
     * title as well as on its pill. */
    char nm[12] = "DRILL-NET 1";
    nm[10] = (char)('1' + which);
    memcpy(out->u.dot11.ssid, nm, 11);
    out->u.dot11.ssid_len = 11;
    out->u.dot11.ie_count = 14;
    out->u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
    if (which == 0u) {
        r->ap_seq = (uint16_t)((r->ap_seq + 3) & 0x0FFF);
        out->u.dot11.seq = r->ap_seq;
    }
}

bool pr_range_next(pr_range_t *r, pharos_event_t *out)
{
    if (!r || !out) {
        return false;
    }
    static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    const uint16_t inten = r->cfg.intensity ? r->cfg.intensity : 500;

    switch (r->cfg.scenario) {
    case PR_SCENARIO_CALM:
        /* Beacons, plus the occasional honest roaming disconnect. Teaches the
         * baseline: this is what "nothing is wrong" looks like. */
        if (r->emitted >= 120) return false;
        r->t_us += 90000; /* ~100 ms beacon interval */
        if ((r->emitted % 20) == 19) {
            mk_mgmt(out, r->t_us, PHAROS_ST_DEAUTH, r->victim, r->ap_bssid,
                    jitter(r, -50, 3), 8, 0);
        } else {
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                    jitter(r, -50, 3), 0, PHAROS_DOT11_F_MFP_SEEN);
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_ROAMING:
        /* One SSID on six BSSIDs. The classic false positive: the range shows
         * the learner that Twin scores this at zero on purpose. */
        if (r->emitted >= 90) return false;
        r->t_us += 80000;
        {
            uint8_t bssid[6];
            memcpy(bssid, r->ap_bssid, 6);
            bssid[5] = (uint8_t)(0x30 + (r->emitted % 6)); /* same OUI, six radios */
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, bssid,
                    jitter(r, -55, 6), 0, PHAROS_DOT11_F_MFP_SEEN);
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_DEAUTH_FLOOD:
        /* Phase 0: establish the real AP so identity has something to compare
         * against. Phase 1: the attacker sprays broadcast deauths, spoofing
         * the AP's address but arriving at a different signal level. */
        if (r->phase == 0) {
            r->t_us += 100000;
            r->ap_seq = (uint16_t)((r->ap_seq + 3) & 0x0FFF);
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                    jitter(r, -45, 2), 0, 0 /* no MFP: the flood will work */);
            out->u.dot11.seq = r->ap_seq;
            out->u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
            if (++r->emitted >= 12) { r->phase = 1; r->emitted = 0; }
            return true;
        }
        {
            const uint32_t total = 40 + (uint32_t)inten;
            if (r->emitted >= total) return false;
            r->t_us += 8000;

            /* The access point does not stop working while it is being
             * attacked, so it keeps beaconing right through the flood. That
             * matters: the sequence-order test needs beacons on both sides of
             * a disconnect before it will say anything. */
            if ((r->emitted % 12u) == 11u) {
                r->ap_seq = (uint16_t)((r->ap_seq + 3) & 0x0FFF);
                mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                        jitter(r, -45, 2), 0, 0);
                out->u.dot11.seq = r->ap_seq;
                out->u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
                r->emitted++;
                return true;
            }

            /* THE COMPETENT ATTACKER. It claims the AP's address AND rides the
             * AP's sequence counter, so the order test has nothing to say. The
             * only thing it cannot fake is where it is standing: it is heard
             * ~23 dB quieter than the access point it claims to be.
             *
             * That is a MEASUREMENT, not a contradiction - which is exactly
             * why this scenario stays capped for a hopping receiver while
             * PR_SCENARIO_DEAUTH_PROVEN does not. The two together are the
             * whole lesson about what confidence is made of. */
            mk_mgmt(out, r->t_us, PHAROS_ST_DEAUTH, BCAST, r->ap_bssid,
                    jitter(r, -68, 3), 7, 0);
            out->u.dot11.seq = r->ap_seq;
            r->emitted++;
            return true;
        }

    case PR_SCENARIO_DEAUTH_PROVEN:
        /* The lesson this one teaches is the difference between a strong
         * suspicion and a proof.
         *
         * The network here advertises 802.11w as REQUIRED, so every management
         * frame it sends is cryptographically protected. The attacker cannot
         * produce a protected frame - that is the entire point of 802.11w - so
         * the deauthentication frames arrive in the clear. A frame that could
         * not have come from the device it names is a contradiction, not a
         * measurement, and a contradiction is just as true when it is heard
         * during a 200 ms visit. This is the scenario where a HOPPING receiver
         * is entitled to alarm, and the flood scenario above is the one where
         * it is not.
         *
         * Phase 2 is the other half: the clients come straight back. */
        if (r->phase == 0) {
            r->t_us += 100000;
            r->ap_seq = (uint16_t)((r->ap_seq + 4) & 0x0FFF);
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                    jitter(r, -52, 2), 0, 0);
            out->u.dot11.seq = r->ap_seq;
            out->u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                                     PHAROS_RSN_F_MFP_CAPABLE |
                                     PHAROS_RSN_F_MFP_REQUIRED;
            if (++r->emitted >= 16) { r->phase = 1; r->emitted = 0; }
            return true;
        }
        /* The storm is over: on to the stampede, in this same call. This
         * used to answer "here is a frame" without writing one. A caller
         * that had kept the last frame untouched played it twice, which
         * nobody noticed; the device, which re-stamps each frame with the
         * real clock as it feeds it, was left holding a frame "due" as many
         * seconds into the drill as the device had been switched on. The
         * drill stopped there, and the clients' return, which is half of
         * what it teaches, was never played on the glass. */
        if (r->phase == 1 && r->emitted >= 60 + (uint32_t)inten / 2u) {
            r->phase = 2;
            r->emitted = 0;
        }
        if (r->phase == 1) {
            r->t_us += 12000;
            r->atk_seq = (uint16_t)((r->atk_seq + 1) & 0x0FFF);
            /* Unprotected, on a network that requires protection. Broadcast
             * every fourth frame, the rest walking a handful of clients. */
            {
                uint8_t dst[6];
                if ((r->emitted % 4u) == 0u) {
                    memcpy(dst, BCAST, 6);
                } else {
                    memcpy(dst, r->victim, 6);
                    dst[5] = (uint8_t)(0xCC + ((r->emitted / 9u) % 3u));
                }
                mk_mgmt(out, r->t_us, PHAROS_ST_DEAUTH, dst, r->ap_bssid,
                        jitter(r, -34, 2), 7, 0);
            }
            out->u.dot11.seq = r->atk_seq;
            r->emitted++;
            return true;
        }
        /* Phase 2: the stampede back. This is the evidence the attack landed.
         *
         * AND THEN THEY USE THE NETWORK, because they are its clients. The
         * drill used to end on the last join. A client that joins and then
         * says nothing is what Harvest watches for - "something keeps
         * joining this network and never using it" - so once the stampede
         * was really played on the device, three of them read as exactly
         * that, and the reading outlived the drill's clean-up and came back
         * on the glass without the drill's mark. One frame of traffic each
         * is what a client that got back on does next. */
        if (r->emitted >= PR_PROVEN_REJOINS + PR_PROVEN_CLIENTS) return false;
        r->t_us += 60000;
        {
            uint8_t client[6];
            memcpy(client, r->victim, 6);
            client[5] = (uint8_t)(0xCC + (r->emitted % PR_PROVEN_CLIENTS));
            if (r->emitted >= PR_PROVEN_REJOINS) {
                mk_data(out, r->t_us, r->ap_bssid, client, r->ap_bssid,
                        jitter(r, -55, 4), 0, 0);
            } else {
                mk_mgmt(out, r->t_us, (r->emitted & 1u) ? PHAROS_ST_ASSOC_REQ
                                                        : PHAROS_ST_AUTH,
                        r->ap_bssid, client, jitter(r, -55, 4), 0, 0);
                /* To an access point, address 3 is the network. */
                memcpy(out->u.dot11.a3, r->ap_bssid, 6);
            }
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_EVIL_TWIN:
        /* Real AP (protected) and a twin (open, software address, louder) both
         * beacon. Feed these into the census/twin table, not the watch.
         * Eleven seconds of it: a twin overheard while hopping is a finding
         * that has to be camped on before it may be called, and a scenario
         * that ended after five seconds stopped before the receiver had
         * earned the claim. */
        if (r->emitted >= 120) return false;
        r->t_us += 90000;
        if (r->emitted & 1) {
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                    jitter(r, -60, 3), 0, PHAROS_DOT11_F_MFP_SEEN | PHAROS_DOT11_F_PROTECTED);
            /* The posture the grades read: WPA2 with 802.11w, a key. */
            out->u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK |
                                     PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_MFP_REQUIRED |
                                     PHAROS_RSN_F_PRIVACY;
            out->u.dot11.sec_flags = PHAROS_SEC_F_CCMP;
            /* A real router says a great deal about itself in a beacon... */
            out->u.dot11.ie_count = 14;
        } else {
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->twin_bssid,
                    jitter(r, -38, 3), 0, 0 /* open: undercuts its sibling */);
            /* ...and a copy stood up in a hurry says the bare minimum. */
            out->u.dot11.ie_count = 5;
        }
        /* One name on both radios: that is what makes it a twin. */
        memcpy(out->u.dot11.ssid, "Home-WiFi", 9);
        out->u.dot11.ssid_len = 9;
        r->emitted++;
        return true;

    case PR_SCENARIO_PROBE_LEAK:
        /* A phone directed-probing for a revealing history, then changing its
         * address but keeping the sequence counter running. Feed to probe. */
        if (r->emitted >= 40) return false;
        r->t_us += 120000;
        {
            uint8_t addr[6];
            memcpy(addr, r->phone, 6);
            if (r->emitted >= 20) {
                addr[1] = 0xEE; /* new random address, second identity */
            }
            mk_mgmt(out, r->t_us, PHAROS_ST_PROBE_REQ, BCAST, addr,
                    jitter(r, -55, 4), 0, 0);
            out->u.dot11.seq = (uint16_t)(100 + r->emitted); /* keeps counting */
            /* The revealing history itself: the names it asks for. */
            {
                static const char *const k_names[3] = { "Home-WiFi", "Hilton Honors",
                                                        "Clinic-Guest" };
                const char *nm = k_names[r->emitted % 3u];
                const uint8_t n = (uint8_t)strlen(nm);
                memcpy(out->u.dot11.ssid, nm, n);
                out->u.dot11.ssid_len = n;
            }
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_BEACON_FLOOD:
        /* Three seconds of an ordinary street - one real network, beaconing
         * with everything a real access point says about itself - and then
         * one radio inventing a new network every 12 ms: a fresh name on a
         * fresh made-up address each time, with the bare minimum in the
         * frame. Names seen once and never again, on software addresses,
         * with nothing in them: the three things Mirage reads together. */
        if (r->emitted >= 30u + 700u) return false;
        if (r->emitted < 30u) {
            r->t_us += 100000;
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                    jitter(r, -55, 3), 0, PHAROS_DOT11_F_MFP_SEEN);
            memcpy(out->u.dot11.ssid, "Home-WiFi", 9);
            out->u.dot11.ssid_len = 9;
            out->u.dot11.ie_count = 14;
        } else {
            const unsigned k = r->emitted - 30u;
            const uint32_t x = xs(r);
            uint8_t fake[6];
            set_mac(fake, 0x02, (uint8_t)(x >> 24), (uint8_t)(x >> 16),
                    (uint8_t)(x >> 8), (uint8_t)x, (uint8_t)k);
            r->t_us += 12000;
            mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, fake,
                    jitter(r, -42, 2), 0, 0);
            static const char k_dig[] = "0123456789";
            char nm[16] = "Free WiFi 000";
            nm[10] = k_dig[(k / 100u) % 10u];
            nm[11] = k_dig[(k / 10u) % 10u];
            nm[12] = k_dig[k % 10u];
            memcpy(out->u.dot11.ssid, nm, 13);
            out->u.dot11.ssid_len = 13;
            out->u.dot11.ie_count = 3; /* name, rates, channel: nothing else */
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_KARMA:
        /* The real access point announces its one name. A phone asks, one
         * after another, for the networks it remembers - and a second radio
         * answers yes to every one of them inside 20 ms, including the real
         * access point's own name, while never announcing any of them
         * itself. Three frames a beat: the honest beacon, the question,
         * the answer that should not exist. */
        if (r->emitted >= 180u) return false;
        {
            static const char *const k_asked[6] = {
                "Home-WiFi", "Hilton Honors", "Clinic-Guest",
                "Airport Free", "CoffeeHouse", "eduroam",
            };
            const unsigned beat = r->emitted / 3u;
            const char *nm = k_asked[beat % 6u];
            const uint8_t n = (uint8_t)strlen(nm);
            switch (r->emitted % 3u) {
            case 0:
                r->t_us += 60000;
                mk_mgmt(out, r->t_us, PHAROS_ST_BEACON, BCAST, r->ap_bssid,
                        jitter(r, -58, 3), 0, PHAROS_DOT11_F_MFP_SEEN);
                memcpy(out->u.dot11.ssid, "Home-WiFi", 9);
                out->u.dot11.ssid_len = 9;
                out->u.dot11.ie_count = 14;
                break;
            case 1:
                r->t_us += 40000;
                mk_mgmt(out, r->t_us, PHAROS_ST_PROBE_REQ, BCAST, r->phone,
                        jitter(r, -52, 4), 0, 0);
                memcpy(out->u.dot11.ssid, nm, n);
                out->u.dot11.ssid_len = n;
                break;
            default:
                r->t_us += 15000;
                mk_mgmt(out, r->t_us, PHAROS_ST_PROBE_RESP, r->phone, r->attacker,
                        jitter(r, -40, 2), 0, 0);
                memcpy(out->u.dot11.ssid, nm, n);
                out->u.dot11.ssid_len = n;
                break;
            }
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_PAIR_SPAM:
        /* Bluetooth, not Wi-Fi. Three real accessories that never change
         * their address or their model, heard about four times a second
         * each - and then, from the fifth second, a gadget throwing pairing
         * prompts twenty times a second, each from an address it has never
         * used before, walking through fourteen different products. The
         * accessories carry on throughout, because a real room does.
         *
         * Nothing here is gated to a scan window: every advertisement that
         * was "sent" is produced. Whoever plays this decides how much of it
         * a scanner would have heard - the drill thins it to the window the
         * radio really keeps - so the same scenario is both the full-hearing
         * fixture and the overheard one. */
        if (r->emitted >= PR_PAIR_SPAM_CALM_EVENTS + PR_PAIR_SPAM_STORM_EVENTS) {
            return false;
        }
        {
            const bool calm = r->emitted < PR_PAIR_SPAM_CALM_EVENTS;
            /* In the storm every fifth advertisement is an accessory's: four
             * prompts and one honest advert in each fifth of a second. */
            const unsigned k = calm ? 0u : (r->emitted - PR_PAIR_SPAM_CALM_EVENTS);
            const bool honest = calm || (k % 5u) == 4u;
            /* THE RANDOM DELAY EVERY REAL ADVERTISER ADDS. Bluetooth makes a
             * device wait a random 0-10 ms on top of its interval, precisely
             * so that two periodic things do not fall into step. Without it
             * this script was exactly periodic at 50 ms, and against a
             * scanner that opens for 10 ms in every 100 it locked in phase:
             * every prompt heard, or none at all, decided by the instant
             * the drill began. */
            const uint32_t adv_delay = xs(r) % 10000u;
            memset(out, 0, sizeof(*out));
            out->type = PHAROS_EV_BLE_ADV;
            pharos_ev_ble_t *b = &out->u.ble;
            uint8_t model;
            if (honest) {
                const unsigned who = (calm ? r->emitted : (k / 5u)) % 3u;
                r->t_us += calm ? (78000u + adv_delay) : 2000u;
                set_mac(b->addr, 0x5C, 0x1B, 0xF4, r->phone[3], r->phone[4],
                        (uint8_t)who);
                model = (uint8_t)(0x30u + who);
                b->rssi = jitter(r, (int8_t)(-52 - (int)who * 6), 2);
            } else {
                const uint32_t x = xs(r);
                r->t_us += (((k % 5u) == 0u) ? 43000u : 45000u) + adv_delay;
                set_mac(b->addr, 0x02, (uint8_t)(x >> 24), (uint8_t)(x >> 16),
                        (uint8_t)(x >> 8), (uint8_t)(k >> 8), (uint8_t)k);
                model = (uint8_t)(1u + (k % PR_PAIR_SPAM_MODELS));
                b->rssi = jitter(r, -40, 2);
            }
            out->t_us = r->t_us;
            b->addr_type = 1; /* random */
            b->adv_type = 0;  /* ADV_IND */
            /* Flags, then Apple's manufacturer data: a Nearby Action - type,
             * length, action flags, and the action type that the tools vary.
             * The shape a pairing prompt has on the air. */
            static const uint8_t k_adv[12] = { 0x02, 0x01, 0x06, 0x07, 0xFF, 0x4C,
                                               0x00, 0x0F, 0x05, 0xC0, 0x00, 0x00 };
            memcpy(b->data, k_adv, sizeof(k_adv));
            b->data[10] = model;
            b->data_len = (uint8_t)sizeof(k_adv);
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_HS_GRAB:
        /* Three seconds of a network in use: the access point beaconing,
         * three clients sending data. Then every 1.2 s one of them is
         * knocked off by a disconnect that claims to come from the access
         * point, rejoins a third of a second later as any client does, and
         * runs the four-way handshake the attacker was waiting for - all
         * four messages, first time, because it knows the passphrase. It
         * then carries on using the network, because it is a real client.
         *
         * Every frame of this is a frame that IS on the air, so a receiver
         * hopping under another watch still hears the order - disconnect,
         * then handshake - and that order, repeated, is the evidence. */
        if (r->emitted >= PR_HS_CALM_EVENTS + PR_HS_GRAB_CYCLES * 7u) return false;
        {
            const bool calm = r->emitted < PR_HS_CALM_EVENTS;
            const unsigned k = calm ? r->emitted : (r->emitted - PR_HS_CALM_EVENTS);
            uint8_t cl[6];
            memcpy(cl, r->victim, 6);
            cl[5] = (uint8_t)(cl[5] + (calm ? (k / 2u) : (k / 7u)) % PR_HS_GRAB_VICTIMS);
            if (calm) {
                r->t_us += 100000;
                if (k & 1u) {
                    mk_data(out, r->t_us, r->ap_bssid, cl, r->ap_bssid,
                            jitter(r, -57, 3), 0, 0);
                } else {
                    mk_drill_beacon(r, out, r->ap_bssid, 0);
                }
            } else {
                switch (k % 7u) {
                case 0: /* the forged disconnect, heard from where the attacker stands */
                    r->t_us += 800000u + (xs(r) % 50000u);
                    mk_mgmt(out, r->t_us, PHAROS_ST_DEAUTH, cl, r->ap_bssid,
                            jitter(r, -68, 3), 7, 0);
                    out->u.dot11.seq = r->ap_seq;
                    break;
                case 1: /* the client comes straight back */
                    r->t_us += 300000;
                    mk_mgmt(out, r->t_us, PHAROS_ST_REASSOC_REQ, r->ap_bssid, cl,
                            jitter(r, -57, 3), 0, 0);
                    memcpy(out->u.dot11.a3, r->ap_bssid, 6);
                    break;
                case 2: /* message 1, from the access point */
                    r->t_us += 60000;
                    mk_data(out, r->t_us, cl, r->ap_bssid, r->ap_bssid,
                            jitter(r, -48, 2), 1, 0);
                    break;
                case 3: /* message 2, from the client: what the attacker came for */
                    r->t_us += 15000;
                    mk_data(out, r->t_us, r->ap_bssid, cl, r->ap_bssid,
                            jitter(r, -57, 3), 2, 0);
                    break;
                case 4: /* message 3: the key fitted */
                    r->t_us += 12000;
                    mk_data(out, r->t_us, cl, r->ap_bssid, r->ap_bssid,
                            jitter(r, -48, 2), 3, 0);
                    break;
                case 5: /* message 4 */
                    r->t_us += 8000;
                    mk_data(out, r->t_us, r->ap_bssid, cl, r->ap_bssid,
                            jitter(r, -57, 3), 4, 0);
                    break;
                default: /* and the client is back on the network */
                    r->t_us += 5000;
                    mk_data(out, r->t_us, r->ap_bssid, cl, r->ap_bssid,
                            jitter(r, -57, 3), 0, 0);
                    break;
                }
            }
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_PMKID:
        /* Three seconds of four networks beaconing. Then one radio on a
         * made-up address works through them, one every 1.5 s: it asks to
         * join, the access point opens the handshake with a message 1 that
         * carries a PMKID - and that is all the radio wanted. It never
         * sends message 2 and never a frame of data. No client is involved
         * and nobody is disconnected, which is why this attack is quiet.
         *
         * The evidence is what does NOT follow, so only a receiver that
         * stayed on the channel can give it. Whoever plays this decides
         * whether that was the case. */
        if (r->emitted >= PR_HS_CALM_EVENTS + PR_PMKID_APPROACHES * 3u) return false;
        {
            const bool calm = r->emitted < PR_HS_CALM_EVENTS;
            const unsigned k = calm ? r->emitted : (r->emitted - PR_HS_CALM_EVENTS);
            const unsigned net = (calm ? k : (k / 3u)) % PR_PMKID_NETWORKS;
            uint8_t ap[6];
            memcpy(ap, r->ap_bssid, 6);
            ap[3] = (uint8_t)(ap[3] + net * 0x11u);
            ap[5] = (uint8_t)(ap[5] + net);
            if (calm) {
                r->t_us += 100000;
                mk_drill_beacon(r, out, ap, net);
            } else {
                switch (k % 3u) {
                case 0: /* the approach */
                    r->t_us += 700000u + (xs(r) % 50000u);
                    mk_mgmt(out, r->t_us, PHAROS_ST_ASSOC_REQ, ap, r->attacker,
                            jitter(r, -40, 2), 0, 0);
                    memcpy(out->u.dot11.a3, ap, 6);
                    break;
                case 1: /* message 1, with the PMKID in it */
                    r->t_us += 40000;
                    mk_data(out, r->t_us, r->attacker, ap, ap,
                            jitter(r, (int8_t)(-48 - (int)net * 4), 2), 1,
                            PHAROS_DOT11_F_PMKID);
                    break;
                default: /* the network carries on; nothing else was said to it */
                    r->t_us += 760000;
                    mk_drill_beacon(r, out, ap, net);
                    break;
                }
            }
        }
        r->emitted++;
        return true;

    case PR_SCENARIO_TAMPER:
        /* Three seconds of one ordinary network, and then for six seconds a
         * second radio works on it three ways at once, the network's own
         * beacons carrying on in between: an announcement that is not from
         * the access point, telling everybody to move to channel 11; a
         * beacon in its name whose elements do not parse; and sign-ins
         * begun from a new invented address every time. Each is one family
         * of evidence, and the three together are what one alone may not
         * say. */
        if (r->emitted >= 30u + 600u) return false;
        if (r->emitted < 30u) {
            r->t_us += 100000;
            mk_drill_beacon(r, out, r->ap_bssid, 0);
        } else {
            const unsigned k = r->emitted - 30u;
            r->t_us += 10000;
            switch (k % 10u) {
            case 0:
                mk_drill_beacon(r, out, r->ap_bssid, 0);
                break;
            case 3:
                mk_mgmt(out, r->t_us, PHAROS_ST_ACTION, BCAST, r->attacker,
                        jitter(r, -40, 2), 0, 0);
                memcpy(out->u.dot11.a3, r->ap_bssid, 6);
                out->u.dot11.sec_flags |= PHAROS_SEC_F_CSA;
                out->u.dot11.csa_channel = 11;
                break;
            case 6:
                mk_drill_beacon(r, out, r->ap_bssid, 0);
                out->u.dot11.rssi = jitter(r, -40, 2);
                out->u.dot11.ie_count = 3;
                out->u.dot11.sec_flags |= PHAROS_SEC_F_IE_BAD;
                break;
            default: {
                const uint32_t x = xs(r);
                uint8_t fake[6];
                set_mac(fake, 0x02, (uint8_t)(x >> 24), (uint8_t)(x >> 16),
                        (uint8_t)(x >> 8), (uint8_t)x, (uint8_t)k);
                mk_mgmt(out, r->t_us, PHAROS_ST_AUTH, r->ap_bssid, fake,
                        jitter(r, -40, 2), 0, 0);
                memcpy(out->u.dot11.a3, r->ap_bssid, 6);
                break;
            }
            }
        }
        r->emitted++;
        return true;

    default:
        return false;
    }
}

/* ---- narration ------------------------------------------------------- */

static const pr_beat_t k_flood_beats[] = {
    { 0,    "A healthy network. Watch the gauge sit in BACKGROUND." },
    { 1200, "Deauth frames begin. Rate climbs; one family lights up." },
    { 2600, "Broadcast target + spoofed identity: three families now agree." },
    { 4000, "Camped, this reaches FLOOD LIKELY. Hopping, it stops at SUSPICIOUS." },
    { 5200, "That gap is the ceiling. Confidence is earned by standing still." },
};

static const pr_beat_t k_proven_beats[] = {
    { 0,    "This network requires protected management frames." },
    { 1600, "So every deauth it sends is signed. These are not." },
    { 3000, "That is a contradiction, not a rate. Hopping does not weaken it." },
    { 4200, "The clients come straight back: the attack landed." },
    { 5400, "Ceiling 88 while hopping. Camping would still buy more." },
};

static const pr_beat_t k_twin_beats[] = {
    { 0,    "Two radios answer to one name. Multiplicity alone scores zero." },
    { 1500, "One is open while its sibling is protected: the posture family." },
    { 3000, "Software address, own channel, far louder: identity + behaviour." },
    { 4200, "All three agree -> TWIN LIKELY. Do not join the loud one." },
};

static const pr_beat_t k_probe_beats[] = {
    { 0,    "A phone announces the networks it remembers, to everyone." },
    { 1800, "It names a workplace and a home. That identifies a person." },
    { 3200, "It changes address. The sequence counter gives it away anyway." },
    { 4200, "Grade: the fix is forgetting old networks, not the address." },
};

static const pr_beat_t k_calm_beats[] = {
    { 0,    "This is the baseline. Learn it, so you know when it breaks." },
    { 2000, "Roaming and idle timeouts produce a little deauth. That is normal." },
};

static const pr_beat_t k_roaming_beats[] = {
    { 0,    "One SSID, six BSSIDs. A naive tool screams evil twin here." },
    { 1800, "Pharos does not: same vendor, same posture. This is roaming." },
    { 3200, "Multiplicity is not evidence. The false positive is the lesson." },
};

static const pr_beat_t k_mirage_beats[] = {
    { 0,    "An ordinary street: one network, saying a lot about itself." },
    { 3000, "Now a new network every 12 ms, each on a made-up address." },
    { 5000, "Seen once, bare frames, software addresses: three families agree." },
    { 8000, "None of them is real. Do not join one to see." },
};

static const pr_beat_t k_karma_beats[] = {
    { 0,    "A phone asks aloud for the networks it remembers." },
    { 1500, "One radio answers yes to every name, within 20 ms." },
    { 3000, "It never announced any of them, and one belongs to a real AP." },
    { 5000, "That is a trap for phones. Forget open networks you do not use." },
};

static const pr_beat_t k_pair_beats[] = {
    { 0,     "Three earbuds, each on one address, each one model." },
    { 5000,  "Now twenty pairing prompts a second, each from a new address." },
    { 9000,  "Overheard, that is only a lead: the watch asks for the radio." },
    { 16000, "On its own turn it counts them properly, and then it says so." },
};

static const pr_beat_t k_grab_beats[] = {
    { 0,     "A network in use: three clients, all talking." },
    { 3000,  "Now each is knocked off in turn, and rejoins at once." },
    { 8000,  "Disconnect, then handshake, again and again: that order is the grab." },
    { 16000, "Heard while hopping it counts. Camped, it is called." },
};

static const pr_beat_t k_pmkid_beats[] = {
    { 0,     "Four networks, beaconing. Nobody new." },
    { 3000,  "One radio joins each in turn, is offered a key, and says nothing." },
    { 9000,  "Overheard, an answer nobody waited for is only a lead." },
    { 18000, "The watch stays to listen. Nothing comes back: a PMKID harvest." },
};

static const pr_beat_t k_tamper_beats[] = {
    { 0,    "One ordinary network, beaconing as it always does." },
    { 3000, "A second radio tells its devices to move to channel 11." },
    { 4000, "Broken beacons in its name, and sign-ins from invented addresses." },
    { 6000, "Three kinds of forged frame at one network: that is somebody's hand." },
};

unsigned pr_range_beats(pr_scenario_t s, const pr_beat_t **beats)
{
    switch (s) {
    case PR_SCENARIO_PAIR_SPAM:     *beats = k_pair_beats;    return 4;
    case PR_SCENARIO_HS_GRAB:       *beats = k_grab_beats;    return 4;
    case PR_SCENARIO_PMKID:         *beats = k_pmkid_beats;   return 4;
    case PR_SCENARIO_TAMPER:        *beats = k_tamper_beats;  return 4;
    case PR_SCENARIO_BEACON_FLOOD:  *beats = k_mirage_beats;  return 4;
    case PR_SCENARIO_KARMA:         *beats = k_karma_beats;   return 4;
    case PR_SCENARIO_DEAUTH_FLOOD:  *beats = k_flood_beats;   return 5;
    case PR_SCENARIO_DEAUTH_PROVEN: *beats = k_proven_beats;  return 5;
    case PR_SCENARIO_EVIL_TWIN:     *beats = k_twin_beats;    return 4;
    case PR_SCENARIO_PROBE_LEAK:    *beats = k_probe_beats;   return 4;
    case PR_SCENARIO_CALM:          *beats = k_calm_beats;    return 2;
    case PR_SCENARIO_ROAMING:       *beats = k_roaming_beats; return 3;
    default:                        *beats = k_calm_beats;    return 0;
    }
}

const char *pr_scenario_name(pr_scenario_t s)
{
    switch (s) {
    case PR_SCENARIO_CALM:          return "Calm network";
    case PR_SCENARIO_ROAMING:       return "Roaming estate";
    case PR_SCENARIO_DEAUTH_FLOOD:  return "Deauth flood";
    case PR_SCENARIO_DEAUTH_PROVEN: return "Proven forgery";
    case PR_SCENARIO_EVIL_TWIN:     return "Evil twin";
    case PR_SCENARIO_PROBE_LEAK:    return "Probe leak";
    case PR_SCENARIO_BEACON_FLOOD:  return "Fake network flood";
    case PR_SCENARIO_KARMA:         return "Bait network";
    case PR_SCENARIO_PAIR_SPAM:     return "Pairing spam";
    case PR_SCENARIO_HS_GRAB:       return "Handshake grab";
    case PR_SCENARIO_PMKID:         return "PMKID harvest";
    case PR_SCENARIO_TAMPER:        return "Network tampering";
    default:                        return "?";
    }
}

const char *pr_scenario_teaches(pr_scenario_t s)
{
    switch (s) {
    case PR_SCENARIO_CALM:
        return "What normal looks like, so a break in it stands out.";
    case PR_SCENARIO_ROAMING:
        return "Why many BSSIDs on one SSID is not an attack.";
    case PR_SCENARIO_DEAUTH_FLOOD:
        return "How a flood earns three families, and why hopping caps it.";
    case PR_SCENARIO_DEAUTH_PROVEN:
        return "Why a contradiction may alarm even from a hopping receiver.";
    case PR_SCENARIO_EVIL_TWIN:
        return "Why an alarm needs the posture gap, not just an odd radio.";
    case PR_SCENARIO_PROBE_LEAK:
        return "How randomisation is defeated, and what actually fixes it.";
    case PR_SCENARIO_BEACON_FLOOD:
        return "Why volume alone is a busy street, and three families a flood.";
    case PR_SCENARIO_KARMA:
        return "How a radio that says yes to every name gives itself away.";
    case PR_SCENARIO_PAIR_SPAM:
        return "Why overheard prompts are a lead, and the watch's own turn the judge.";
    case PR_SCENARIO_HS_GRAB:
        return "Why a disconnect and then a handshake, repeated, is a capture.";
    case PR_SCENARIO_PMKID:
        return "Why silence only counts when somebody stayed to hear it.";
    case PR_SCENARIO_TAMPER:
        return "Why one odd frame is noted, and three kinds at one network are a hand.";
    default:
        return "";
    }
}
