/* Pharos - how sure is it, and what is that based on
 *
 * Pure C, no allocation, no dependencies. Used by the engines to grade their
 * own signatures and by the UI to draw the grade.
 *
 * ---------------------------------------------------------------------------
 * WHY A SECOND SCALE, WHEN THERE IS ALREADY A CEILING
 *
 * Pharos ceilings the VERDICT: "this observation could not have earned more
 * than 60, because the radio was hopping and heard 7% of the channel". That
 * is a statement about COVERAGE and it is a good one.
 *
 * It says nothing about whether the individual facts underneath are solid. A
 * verdict of 85 built on one registry-confirmed OUI and a verdict of 85 built
 * on four guesses print the same number, and an operator has no way to tell
 * them apart. SquachWatch-CYD grades each signature High/Medium/Low and gates
 * alerts on a minimum; that is a better-shaped version of this project's own
 * honesty principle and the idea is theirs. The implementation is not, and
 * nor is any of their data - they are GPL-3.0 and this is MIT.
 *
 * Three grades, because a fourth is a distinction nobody can hold:
 *
 *   HIGH    The registry says so. An IEEE MA-L assignment to the named
 *           company; a Bluetooth SIG company identifier; a field decoded
 *           from a published standard. Checkable by anyone with the spec.
 *   MEDIUM  Consistent with the named thing and not proof of it. A block
 *           registered to a company that makes several kinds of product; an
 *           ODM who is known to build for that vendor.
 *   LOW     A pattern this project has observed and cannot source. Shown,
 *           never alarmed on, unless the operator lowers the filter.
 *
 * THE GRADE IS A PROPERTY OF THE SIGNATURE, not of the sighting - a LOW row
 * matched perfectly is still LOW. That is what makes it checkable.
 */
#ifndef PHAROS_CONF_H
#define PHAROS_CONF_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PH_CONF_LOW = 0,
    PH_CONF_MED,
    PH_CONF_HIGH,
    PH_CONF_N,
} ph_conf_t;

/* Where a signature came from, carried alongside the grade so the detail
 * page can print it. A claim with no source is not a signature, it is a
 * rumour, and this field is what stops one being added. */
typedef enum {
    PH_SRC_NONE = 0,
    PH_SRC_IEEE,     /* IEEE MA-L / MA-M / MA-S registry              */
    PH_SRC_BTSIG,    /* Bluetooth SIG assigned numbers                */
    PH_SRC_STANDARD, /* a published standard: ASTM F3411, 802.11, ... */
    PH_SRC_VENDOR,   /* vendor documentation                          */
    PH_SRC_OBSERVED, /* measured here, unsourced. Always LOW.         */
    PH_SRC_N,
} ph_src_t;

const char *ph_conf_name(ph_conf_t c);  /* "HIGH" / "MEDIUM" / "LOW" */
const char *ph_conf_short(ph_conf_t c); /* "HI" / "MED" / "LO"       */
const char *ph_src_name(ph_src_t s);

/* THE RULE THAT KEEPS THE GRADES HONEST.
 *
 * An unsourced observation may not be graded above LOW, and a registry hit
 * may not be graded below MEDIUM. Without this the grade is just a number an
 * author typed, which is what makes most confidence scores worthless. Called
 * by every signature table's self-test, so a bad row fails the build rather
 * than shipping as a quiet over-claim. */
bool ph_conf_legal(ph_conf_t c, ph_src_t s);

/* How a segment of the evidence bar is filled, for a given confidence. The
 * numbers are opacity percentages; LOW draws as an outline with no fill,
 * which is visibly a different KIND of mark rather than a dimmer one. An
 * operator should not have to compare two greys to know whether the device
 * is sure. */
uint8_t ph_conf_fill_pct(ph_conf_t c);
bool ph_conf_outline_only(ph_conf_t c);

/* ---- the alert filter ------------------------------------------------
 *
 * The operator's floor. Nothing below it may raise an alert, anywhere on the
 * device. It is a standing preference, not session state - see the note in
 * pharos_app.md about watch_mount() clearing operator intent - so it lives in
 * NVS and the UI restores it.
 *
 * The DEFAULT IS MEDIUM, not LOW. A detector shipped wide open teaches its
 * operator to ignore it in the first hour, and then the one real finding
 * arrives into a habit of dismissal. Somebody who wants everything can say
 * so; nobody can un-learn the habit. */
#define PH_FILTER_DEFAULT PH_CONF_MED

bool ph_alert_passes(ph_conf_t evidence, ph_conf_t filter);


#ifdef __cplusplus
}
#endif

#endif /* PHAROS_CONF_H */
