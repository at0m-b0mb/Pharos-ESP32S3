/* Pharos - 802.11 frame dissection, pure and host-testable.
 *
 * Split out of the radio component on purpose: the promiscuous callback runs
 * inside the Wi-Fi driver task with a hard time budget, so the only thing it
 * is allowed to do is fill a pharos_ev_dot11_t from the fixed header. Any
 * parsing that walks information elements happens later, on the analytics
 * core, against a copied buffer - and because none of it touches ESP-IDF, all
 * of it runs in the host tests.
 */
#ifndef PHAROS_DOT11_H
#define PHAROS_DOT11_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Count the information elements in a management frame body, from `start`.
 * See the note on the definition: beacon richness separates an access point
 * from a hand-built frame, and it needs only one beacon to say so. */
uint8_t pharos_dot11_ie_count(const uint8_t *body, size_t len, size_t start);

/* WHERE THIS FRAME'S ELEMENTS START, AND WHETHER THEY ARE THERE AT ALL.
 *
 * Two different questions that were being answered by one flag in the radio
 * glue, with a remote memory-safety bug in the gap between them. Which offset
 * the elements begin at is a property of the SUBTYPE - beacons and probe
 * responses carry twelve bytes of fixed parameters first. Whether they are
 * reachable is a property of THIS FRAME's length.
 *
 * Conflated, `body_len - 12` on a 28-byte beacon underflowed to 65528 and a
 * parser walked 64 KB past the receive buffer. Answered separately, a runt
 * frame simply carries no elements.
 *
 * Here rather than in the radio because the radio is ESP-only and cannot be
 * host-tested, and this is exactly the arithmetic that needs a test. Returns
 * false when the frame is too short to hold its own fixed parameters. */
bool pharos_dot11_ie_window(uint8_t subtype, size_t body_len,
                            size_t *out_off, size_t *out_len);

/* IS THIS SUBTYPE'S BODY AN ELEMENT CHAIN AT ALL?
 *
 * Not the same question as pharos_dot11_ie_window(), which answers "is the
 * body long enough to hold its fixed parameters". For a subtype that HAS no
 * fixed parameters the offset is zero, the length test cannot fail, and that
 * function returns true unconditionally - so using it as a subtype test reads
 * correct and is not.
 *
 * It was used that way, and a crafted deauthentication frame could have its
 * two-byte reason code parsed as the first tag/len pair of an element chain -
 * letting anyone in range assert a router make, model and an exposed WPS PIN
 * against any BSSID they named. This is the test that was meant. */
bool pharos_dot11_body_is_ie_chain(uint8_t subtype);

/* Fixed-header parse. buf points at the start of the MAC header, len is what
 * the radio handed us. Returns false if the frame is too short to trust.
 * Fills type/subtype/addresses/seq/flags; the caller supplies rssi/channel. */
bool pharos_dot11_parse_header(const uint8_t *buf, size_t len, pharos_ev_dot11_t *out);

/* Reason or status code for the subtypes that carry one, appended to the
 * event by the caller. Returns false when the frame carries none - or
 * carries one this receiver cannot read: a frame with the Protected bit set
 * is ciphertext from the end of the header on. */
bool pharos_dot11_reason(const uint8_t *buf, size_t len, const pharos_ev_dot11_t *hdr,
                         uint16_t *out_reason);

/* Robust-management-frame posture, read from the RSN element of a beacon or
 * probe response. This decides whether a deauthentication flood aimed at the
 * network would even work: with MFP required, forged deauths are discarded
 * by the client, and Pharos reports the attempt rather than an outage. */
typedef struct {
    bool has_rsn;
    bool mfp_capable; /* RSN capabilities bit 7 (MFPC) */
    bool mfp_required; /* RSN capabilities bit 6 (MFPR) */
    bool has_sae;      /* WPA3-Personal AKM present (SAE, SAE-EXT-KEY, FT forms) */
    bool has_psk;      /* WPA2-PSK AKM present       */
    bool has_owe;      /* Opportunistic Wireless Encryption */
    bool has_8021x;    /* an enterprise AKM (802.1X / FT / SHA-256 variants) */
    bool has_other_akm;/* an AKM this parser does not know             */
    bool tkip_pairwise;/* TKIP offered as a pairwise cipher            */
    bool ccmp_pairwise;/* CCMP or GCMP offered                         */
} pharos_rsn_t;

/* body points just past the 24-byte MAC header of a beacon/probe response,
 * i.e. at the fixed parameters (timestamp/interval/capability), and len is
 * the remaining length. Tolerant of truncation: a malformed element chain
 * stops the walk instead of reading past the buffer. */
bool pharos_dot11_rsn(const uint8_t *body, size_t len, pharos_rsn_t *out);

/* The Privacy bit of a beacon or probe response body (capability field,
 * bit 4): the network needs a key. False for a body too short to say. */
bool pharos_dot11_privacy(const uint8_t *body, size_t len);

/* Is there a vendor-specific element (221) with this OUI and type ANYWHERE
 * in the chain from `start`? Not just the first one: an access point carries
 * several (WMM, Microsoft, WPS...) in an order that differs between its
 * beacons and its probe responses, and checking only the first made WPS
 * blink in and out frame by frame - which Sentinel then read as the network's
 * security dropping. */
bool pharos_dot11_has_vendor_ie(const uint8_t *body, size_t len, size_t start,
                                const uint8_t oui[3], uint8_t type);

/* The pairwise ciphers offered by the original WPA element (vendor element
 * 00-50-F2 type 1), from `start`. Returns true when that element is there,
 * whatever it offers.
 *
 * It matters apart from the RSN element because of mixed mode: an access
 * point that offers WPA2 with CCMP in its RSN element and WPA with TKIP in
 * this one still lets a client join under TKIP. Only the PAIRWISE list is
 * read. The group cipher is TKIP in nearly every mixed-mode network and says
 * nothing about what a client may negotiate for its own traffic.
 *
 * An element that stops after its version, or after the group cipher, is
 * offering the default, which the WPA specification makes TKIP. One that
 * stops anywhere else was cut short, and sets neither flag. */
bool pharos_dot11_wpa1_pairwise(const uint8_t *body, size_t len, size_t start,
                                bool *tkip, bool *ccmp);

/* Locates one information element in a beacon/probe-response body. Returns a
 * pointer to the element payload and sets *out_len, or NULL. */
const uint8_t *pharos_dot11_find_ie(const uint8_t *body, size_t len, uint8_t id,
                                    uint8_t *out_len);

/* Same walk, but starting at an explicit offset into the body. Beacons and
 * probe RESPONSES carry 12 bytes of fixed parameters before the element chain;
 * probe REQUESTS carry none, so passing the wrong start silently skips their
 * first element - which is the SSID, the only one that matters. */
const uint8_t *pharos_dot11_find_ie_from(const uint8_t *body, size_t len,
                                         size_t start, uint8_t id,
                                         uint8_t *out_len);

/* WPA 4-way handshake visibility.
 *
 * The handshake is what an attacker actually wants: capture it and the
 * passphrase can be attacked offline, at leisure, with no further contact
 * with the network. Two things make it observable to a purely passive
 * receiver, and both are worth stating plainly:
 *
 *   - Messages 1 and 2 are exchanged BEFORE the pairwise key is installed,
 *     so they are not protected at the 802.11 layer. A listener reads them.
 *     Messages 3 and 4 usually are protected, and Pharos does not pretend to
 *     see inside them.
 *   - Message 1 may carry a PMKID. That is the clientless attack: an attacker
 *     associates to the AP itself and the AP hands over a PMKID with no
 *     client involved at all - no deauthentication, no waiting, no victim.
 *
 * Pharos detects that this is happening. It does not store nonces, MICs or
 * key data, and it could not complete a handshake if it wanted to: it has no
 * transmitter. This is the defender learning that their handshakes are being
 * collected. */
typedef struct {
    uint8_t msg;      /* 1..4, or 0 when this is not a pairwise EAPOL-Key */
    bool has_pmkid;   /* message 1 carried a PMKID KDE (clientless route) */
    bool is_pairwise; /* group-key rekeys are ordinary housekeeping       */
} pharos_eapol_t;

/* buf/len are the whole frame, starting at the MAC header. Returns false when
 * the frame is not an unprotected EAPOL-Key, which includes every ordinary
 * data frame - so this is safe (and cheap) to call on anything. */
bool pharos_dot11_eapol(const uint8_t *buf, size_t len, pharos_eapol_t *out);

bool pharos_dot11_ie_well_formed(const uint8_t *body, size_t len, size_t start);

#define PHAROS_IE_SSID 0
#define PHAROS_IE_DS_PARAM 3
#define PHAROS_IE_CSA  37
#define PHAROS_IE_RSN  48

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_DOT11_H */
