/* Pharos - the event vocabulary
 *
 * Everything the radios hear becomes one of these, and nothing else crosses
 * from the ingest core to the analytics core. The struct is deliberately
 * fixed-size and free of pointers: the producer is an ISR-adjacent callback
 * in the Wi-Fi driver task that must return in single-digit microseconds, so
 * it copies a summary and moves on. The frame itself is not kept: there is
 * no capture ring, and nothing downstream ever sees more than this summary.
 */
#ifndef PHAROS_EVENT_H
#define PHAROS_EVENT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PHAROS_EV_NONE = 0,
    PHAROS_EV_DOT11,     /* one 802.11 frame header, any type   */
    PHAROS_EV_BLE_ADV,   /* one BLE advertising report          */
    PHAROS_EV_DWELL,     /* the scanner finished a channel dwell */
    PHAROS_EV_WPS,       /* an AP volunteered its make and model */
    PHAROS_EV_MOTION,    /* IMU gesture or orientation change   */
    PHAROS_EV_ACOUSTIC,  /* mic band-energy summary, no audio   */
    PHAROS_EV_SYSTEM,    /* battery, storage, thermal           */
} pharos_ev_type_t;

/* 802.11 frame types, as they appear on the wire. */
#define PHAROS_FT_MGMT 0
#define PHAROS_FT_CTRL 1
#define PHAROS_FT_DATA 2

/* Management subtypes Pharos cares about. */
#define PHAROS_ST_ASSOC_REQ    0x00
#define PHAROS_ST_ASSOC_RESP   0x01
#define PHAROS_ST_REASSOC_REQ  0x02
#define PHAROS_ST_PROBE_REQ    0x04
#define PHAROS_ST_PROBE_RESP   0x05
#define PHAROS_ST_BEACON       0x08
#define PHAROS_ST_DISASSOC     0x0A
#define PHAROS_ST_AUTH         0x0B
#define PHAROS_ST_DEAUTH       0x0C
#define PHAROS_ST_ACTION       0x0D

#define PHAROS_DOT11_F_RETRY      (1u << 0)
#define PHAROS_DOT11_F_PROTECTED  (1u << 1)
#define PHAROS_DOT11_F_TO_DS      (1u << 2)
#define PHAROS_DOT11_F_FROM_DS    (1u << 3)
#define PHAROS_DOT11_F_BROADCAST  (1u << 4) /* addr1 is ff:ff:ff:ff:ff:ff */
#define PHAROS_DOT11_F_MFP_SEEN   (1u << 5) /* frame carried an MMIE      */
#define PHAROS_DOT11_F_PMKID      (1u << 6) /* EAPOL M1 carried a PMKID KDE */
/* The beacon carried Pwnagotchi "whisper" elements.
 *
 * A Pwnagotchi advertises itself to other Pwnagotchi with an ordinary 802.11
 * beacon that has NO SSID and a set of non-standard information elements
 * carrying a chunked JSON payload:
 *
 *   222 (0xDE) whisper payload      224 (0xE0) whisper identity
 *   225 (0xE1) whisper signature    226 (0xE2) whisper stream header
 *
 * It also transmits from a hardcoded source address, de:ad:be:ef:de:ad. Two
 * independent signals, which is why both are carried: forks change the address
 * far more readily than they change the protocol. */
#define PHAROS_DOT11_F_WHISPER    (1u << 7)

/* RSN posture, distilled from the beacon's RSN element into one byte.
 *
 * Carried on the event because the alternative - a second "capture ring" the
 * analytics core walks for element chains - was designed but never built, and
 * in the meantime EVERY name-dependent lens was inert: Census graded nothing
 * because it never saw an RSN element, and Twin grouped nothing because every
 * SSID it was handed was empty. */
#define PHAROS_RSN_F_PRESENT      (1u << 0)
#define PHAROS_RSN_F_MFP_CAPABLE  (1u << 1)
#define PHAROS_RSN_F_MFP_REQUIRED (1u << 2)
#define PHAROS_RSN_F_SAE          (1u << 3)
#define PHAROS_RSN_F_PSK          (1u << 4)
#define PHAROS_RSN_F_OWE          (1u << 5)
#define PHAROS_RSN_F_WPS          (1u << 6)
/* THE NETWORK NEEDS A KEY: the Privacy bit of a beacon's or probe response's
 * capability field. Not PHAROS_DOT11_F_PROTECTED, the frame-control bit a
 * beacon never sets - three lenses read that as the network's posture, so a
 * WEP network could never be told from an open one. */
#define PHAROS_RSN_F_PRIVACY      (1u << 7)

/* The rest of a network's posture, which the grades need and the byte above
 * had no room for: without these a WEP or WPA1 router read as open, mixed
 * TKIP/CCMP read as pure CCMP, and enterprise networks were not graded. */
#define PHAROS_SEC_F_WPA1_IE      (1u << 0) /* legacy WPA vendor element    */
#define PHAROS_SEC_F_TKIP         (1u << 1) /* TKIP offered pairwise        */
#define PHAROS_SEC_F_CCMP         (1u << 2) /* CCMP/GCMP offered pairwise   */
#define PHAROS_SEC_F_AKM_8021X    (1u << 3) /* enterprise authentication    */
#define PHAROS_SEC_F_AKM_OTHER    (1u << 4) /* an AKM the parser cannot name */
#define PHAROS_SEC_F_CSA          (1u << 5) /* frame carries a CSA element    */
#define PHAROS_SEC_F_IE_BAD       (1u << 6) /* malformed IE in element chain  */
#define PHAROS_SEC_F_SAE_COMMIT   (1u << 7) /* auth frame: SAE commit (alg 3) */

#define PHAROS_EV_SSID_MAX 32

typedef struct {
    uint8_t a1[6]; /* receiver / destination */
    uint8_t a2[6]; /* transmitter            */
    uint8_t a3[6]; /* BSSID, usually         */
    uint16_t seq;  /* 12-bit sequence number */
    uint16_t reason_or_status;

    /* THE DURATION FIELD, WHICH IS WHERE TOOLS GIVE THEMSELVES AWAY.
     *
     * Bytes 2-3 of every 802.11 header: how long the sender is reserving the
     * medium for, in microseconds. A real access point computes it from the
     * frame it is about to send and the rate it will use, so across a normal
     * capture it VARIES.
     *
     * An attack tool usually does not compute anything. It ships a template
     * with the field baked in, so every frame carries the same value -
     * 0x013A is the Marauder / Evil-M5 family, and a flat 0 is common in
     * hand-rolled injectors. It is two bytes we were already walking past,
     * and it is one of the few fields a tool has no reason to randomise. */
    uint16_t duration;

    /* THE ACCESS POINT'S OWN CLOCK, FROM A BEACON.
     *
     * Eight bytes at the start of a beacon body: microseconds since that AP
     * started, counted by its own crystal. Zero for every other frame type.
     *
     * It is here because it is the one field in a beacon an attacker cannot
     * simply copy: the BSSID, the SSID and the capability bits are theirs to
     * write, but the RATE their oscillator runs at is a property of the part.
     * See pharos_skew.h. */
    uint64_t tsf;
    int8_t rssi;
    uint8_t channel;    /* where the RECEIVER was tuned when it heard this */
    /* WHERE THE ACCESS POINT IS, from a beacon's or probe response's DS
     * Parameter Set; 0 when the frame does not say. Not the same thing as
     * `channel`: 2.4 GHz channels overlap, so a router on 6 is heard with
     * the receiver on 5 or 7, and recording that as its channel made
     * Sentinel report ordinary routers as having MOVED. */
    uint8_t ap_channel;
    uint8_t type;    /* PHAROS_FT_*  */
    uint8_t subtype; /* PHAROS_ST_*  */
    uint8_t flags;   /* PHAROS_DOT11_F_* */
    uint8_t rate_idx;

    /* HOW BIG THE FRAME WAS.
     *
     * Carried for one reason: a device that uploads CONTINUOUSLY is the shape
     * of a camera, and nothing else on this device could measure that. Frame
     * counts alone cannot - a chatty sensor sends many tiny frames and a
     * camera sends few large ones - so the size is what separates them.
     *
     * No payload is copied and none is readable: on a protected network the
     * body is ciphertext. This is the length of the envelope, which is all
     * that is needed and all that is available. */
    uint16_t frame_len;
    /* EAPOL-Key message number 1..4, or 0 when the frame is not one.
     *
     * Only the pairwise 4-way handshake is identified, and only messages 1
     * and 2 are reliably visible: they are exchanged BEFORE the PTK is
     * installed, so they travel unprotected and a passive receiver can read
     * them. That is precisely the pair an attacker needs for offline
     * cracking, which is why noticing them is worth the byte. */
    uint8_t eapol;

    /* The network name and security posture, parsed in the hot path for the
     * three subtypes that carry them (beacon, probe response, probe request).
     * Bounded and copied - never a pointer into the driver's buffer, which is
     * recycled the moment the callback returns. */
    uint8_t ssid_len;
    uint8_t rsn_flags; /* PHAROS_RSN_F_*; 0 for frames that carry no RSN */
    uint8_t sec_flags; /* PHAROS_SEC_F_*: ciphers, legacy WPA, enterprise  */
    /* How many information elements the beacon carried. A real access point
     * dresses richly - a dozen or more; a hand-built flood frame carries the
     * three or four that make a phone list the name. Zero for frames that are
     * not beacons or probe responses. */
    uint8_t ie_count;
    uint8_t csa_channel;
    /* One byte longer than the longest legal SSID, so a full 32-character
     * name still fits WITH a terminator. Consumers read ssid_len, but the
     * console and the glass read the string, and a 32-byte buffer holding 32
     * characters has nowhere to put the NUL. */
    char ssid[PHAROS_EV_SSID_MAX + 1];
} pharos_ev_dot11_t;

#define PHAROS_BLE_ADV_MAX 31

typedef struct {
    uint8_t addr[6];
    /* 0 = public, anything else = random. That is all the radio is told.
     * WHICH kind of random (static, resolvable, non-resolvable) is in the
     * top two bits of the address itself. */
    uint8_t addr_type;
    uint8_t adv_type;  /* ADV_IND, ADV_NONCONN_IND, SCAN_RSP ... */
    int8_t rssi;
    uint8_t data_len;
    uint8_t data[PHAROS_BLE_ADV_MAX];
} pharos_ev_ble_t;

/* THE LENGTH, NEVER LARGER THAN THE BUFFER THAT HOLDS IT.
 *
 * The radio clamps data_len to PHAROS_BLE_ADV_MAX when it fills the event, so
 * on a well-formed event this changes nothing. It exists for the event that is
 * NOT well formed: the payload is a union, and anything that lets an 802.11
 * event's bytes land in a BLE event's length byte hands every advertisement
 * walker a length an attacker picked, against a 31-byte array. That happened -
 * three lenses shared one single-producer ring between two radio tasks.
 *
 * The ring is fixed. This is here because a walker that trusts a length wider
 * than its own buffer is one bad event away from reading out of bounds, and
 * the walkers should not have to know how the event reached them. */
/* COPY TEXT THAT CAME OFF THE AIR FROM A STRANGER.
 *
 * An SSID is thirty-two bytes chosen entirely by whoever is transmitting, and
 * a BLE local name is chosen the same way. Both are drawn onto the glass, both
 * are printed to the serial console, and both go into reports. Raw, a control
 * byte corrupts the console - and an ESC byte starts an ANSI escape sequence,
 * which means a network name within radio range can move the operator's
 * terminal cursor, recolour it, or clear it.
 *
 * SO IT DROPS CONTROL CHARACTERS, AND ONLY CONTROL CHARACTERS.
 *
 * The first version of this kept ASCII and nothing else, which was a far worse
 * bug than the one it fixed. Every byte of a UTF-8 name is >= 0x80, so
 * "小明的WiFi", "张三的WiFi" and "李四的WiFi" all collapsed to the four bytes
 * "WiFi" - byte-identical. Census groups access points by exact name match and
 * hands any group of two or more to the evil-twin scorer, so three unrelated
 * neighbours became one name on three radios with different channels, signal
 * levels and security, and the device named an innocent router as an
 * impersonator and told the operator not to join it. A name with no ASCII at
 * all came back EMPTY, which is this firmware's encoding of "hidden", so such
 * networks vanished from Ward's adopt list entirely.
 *
 * An attacker picks those bytes, so they could manufacture a colliding group
 * on purpose - and because the lens keeps only its highest-scoring group, a
 * decoy could suppress a real evil twin.
 *
 * A high byte is somebody's language. The glass may not have a glyph for it
 * and will draw a box, which is honest; silently merging distinct networks is
 * not. Returns the number of bytes written. */
static inline unsigned pharos_copy_printable(char *dst, unsigned cap,
                                             const uint8_t *src, unsigned len)
{
    unsigned w = 0;
    if (!dst || cap == 0u) {
        return 0;
    }
    if (src) {
        for (unsigned i = 0; i < len && w + 1u < cap; i++) {
            const unsigned char c = src[i];
            /* C0 controls, and DEL. Everything at or above 0x80 is kept: it is
             * UTF-8, not a control code. */
            if (c < 0x20u || c == 0x7Fu) {
                continue;
            }
            dst[w++] = (char)c;
        }
    }
    while (w && dst[w - 1] == ' ') {
        w--; /* trailing padding is common and looks like a bug on the glass */
    }
    dst[w] = '\0';
    return w;
}

/* NIMBLE HANDS ADDRESSES OVER LEAST-SIGNIFICANT BYTE FIRST.
 *
 * Everything else in this firmware carries a MAC the way 802.11 does and the
 * way people write one down: most significant byte first. The OUI table is
 * matched against mac[0..2], and the random-address class lives in the top two
 * bits of mac[0].
 *
 * Copied straight across, a BLE address arrives backwards, so the OUI lookup
 * reads the device-specific half, the address class reads a device-specific
 * byte, and the "last three bytes" every list prints to identify a device are
 * actually its vendor bytes - the least distinguishing part it has.
 *
 * Confirmed against live air before it was changed: of seven Apple
 * advertisers in the room (manufacturer ID 0x004C), six had the resolvable-
 * private-address signature 01xxxxxx in the LAST byte rather than the first,
 * which is only possible if the most significant byte is at index 5. */
static inline void pharos_ev_ble_addr_set(uint8_t dst[6], const uint8_t le[6])
{
    for (unsigned i = 0; i < 6u; i++) {
        dst[i] = le[5u - i];
    }
}

static inline uint8_t pharos_ev_ble_len(const pharos_ev_ble_t *b)
{
    return (b->data_len > PHAROS_BLE_ADV_MAX) ? (uint8_t)PHAROS_BLE_ADV_MAX
                                              : b->data_len;
}

typedef struct {
    uint8_t channel;
    uint8_t band;         /* 0 = 2.4 GHz */
    uint16_t frames;      /* frames seen during the dwell      */
    uint16_t retries;     /* of those, how many were retries   */
    uint16_t dwell_ms;    /* how long we actually sat there    */
    int8_t noise_floor;   /* dBm, quartile estimate            */
    int8_t peak_rssi;
    uint16_t busy_permil; /* airtime occupancy, per mille      */
    /* FRAMES THAT ARRIVED AND WERE BROKEN.
     *
     * Every other number here counts frames that decoded. This counts the
     * ones the radio heard and could not resolve - failed FCS. It is the
     * difference between "frames are not arriving" and "frames are arriving
     * corrupted", and only the second is direct evidence of interference: a
     * jammer does not merely reduce traffic, it breaks it.
     *
     * Zero unless a lens asked for it; see want_fcsfail. */
    uint16_t fcs_fail;
} pharos_ev_dwell_t;

typedef struct {
    uint8_t kind;   /* wrist-raise, shake, flip, still */
    int16_t pitch_cdeg, roll_cdeg, yaw_cdeg;
} pharos_ev_motion_t;

typedef struct {
    uint16_t band_hz_lo, band_hz_hi;
    int16_t level_dbfs_x10;
} pharos_ev_acoustic_t;

typedef struct {
    uint8_t code;
    int32_t value;
} pharos_ev_system_t;

/* WHAT AN ACCESS POINT SAID ABOUT ITSELF.
 *
 * Access points supporting Wi-Fi Protected Setup broadcast their manufacturer
 * and model in every beacon, in cleartext (see pharos_wps.h). That is the
 * difference between "a TP-Link router", which nobody can look a CVE up
 * against, and "Archer C7 v2", which they can.
 *
 * It is a separate event rather than fields on the beacon because beacons
 * arrive ten times a second per access point and this changes never - the
 * radio emits ONE of these the first time it hears a given BSSID advertise a
 * model, and nothing after. A hundred identical strings an hour would cost the
 * ring buffer real capacity to say the same thing repeatedly. */
typedef struct {
    uint8_t bssid[6];
    char vendor[24];
    char model[32];
    bool pin_exposed; /* WPS 1.0 + PIN + configured + unlocked */
} pharos_ev_wps_t;

typedef struct pharos_event {
    uint64_t t_us;   /* monotonic, filled by the producer */
    uint8_t type;    /* pharos_ev_type_t */
    uint8_t src;     /* which ingest path produced it     */
    uint16_t serial; /* wraps; lets a lens spot gaps      */
    union {
        pharos_ev_dot11_t dot11;
        pharos_ev_ble_t ble;
        pharos_ev_dwell_t dwell;
        pharos_ev_motion_t motion;
        pharos_ev_acoustic_t acoustic;
        pharos_ev_system_t system;
        pharos_ev_wps_t wps;
    } u;
} pharos_event_t;

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_EVENT_H */
