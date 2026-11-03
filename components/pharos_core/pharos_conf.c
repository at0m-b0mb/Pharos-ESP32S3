/* Pharos - the confidence contract. See pharos_conf.h for why it exists. */
#include "pharos_conf.h"


const char *ph_conf_name(ph_conf_t c)
{
    switch (c) {
    case PH_CONF_HIGH: return "HIGH";
    case PH_CONF_MED:  return "MEDIUM";
    case PH_CONF_LOW:  return "LOW";
    default:           return "LOW";
    }
}

const char *ph_conf_short(ph_conf_t c)
{
    switch (c) {
    case PH_CONF_HIGH: return "HI";
    case PH_CONF_MED:  return "MED";
    case PH_CONF_LOW:  return "LO";
    default:           return "LO";
    }
}

const char *ph_src_name(ph_src_t s)
{
    switch (s) {
    case PH_SRC_IEEE:     return "IEEE registry";
    case PH_SRC_BTSIG:    return "Bluetooth SIG";
    case PH_SRC_STANDARD: return "published standard";
    case PH_SRC_VENDOR:   return "vendor docs";
    case PH_SRC_OBSERVED: return "observed here";
    case PH_SRC_NONE:
    default:              return "unsourced";
    }
}

bool ph_conf_legal(ph_conf_t c, ph_src_t s)
{
    if (c >= PH_CONF_N || s >= PH_SRC_N) {
        return false;
    }
    /* An unsourced claim cannot be better than LOW. This is the rule that
     * makes the grade mean anything: without it the grade is a number an
     * author typed next to a guess, which is how most confidence scores end
     * up worthless. */
    if (s == PH_SRC_NONE || s == PH_SRC_OBSERVED) {
        return c == PH_CONF_LOW;
    }
    /* ...and a registry hit cannot be graded LOW. Grading down a checkable
     * fact is the other failure, and it is the one that hides findings: a
     * row that IS in the IEEE registry, marked LOW, is filtered out by an
     * operator's default floor and never seen. */
    return c >= PH_CONF_MED;
}

uint8_t ph_conf_fill_pct(ph_conf_t c)
{
    switch (c) {
    case PH_CONF_HIGH: return 100;
    case PH_CONF_MED:  return 55;
    case PH_CONF_LOW:
    default:           return 0; /* outline only - see below */
    }
}

bool ph_conf_outline_only(ph_conf_t c)
{
    /* LOW is drawn as a DIFFERENT KIND OF MARK, not a fainter one.
     *
     * The first draft ran 100/60/25 percent fills, and on an AMOLED at arm's
     * length a 25% fill and a 60% fill are the same grey. Asking somebody to
     * tell two greys apart to learn whether the device is sure is not a
     * confidence display. An outline is categorically different and reads
     * instantly, in any light. */
    return c == PH_CONF_LOW;
}

bool ph_alert_passes(ph_conf_t evidence, ph_conf_t filter)
{
    if (evidence >= PH_CONF_N) {
        return false;
    }
    if (filter >= PH_CONF_N) {
        filter = PH_FILTER_DEFAULT;
    }
    return evidence >= filter;
}
