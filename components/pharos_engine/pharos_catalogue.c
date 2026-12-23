/* Pharos - the catalogue. See pharos_catalogue.h for the rules it lives by.
 *
 * EVERY PREFIX BELOW WAS LOOKED UP IN THE IEEE REGISTRY WHILE THIS FILE WAS
 * WRITTEN, on 2026-11-03, against all three of oui.csv, mam.csv and
 * oui36.csv. The `registrant` field on each row is the organisation name
 * exactly as the registry spells it, so tools/check_catalogue.py can compare
 * strings rather than trust this file - and so the detail page can show the
 * operator what the claim actually rests on.
 *
 * Re-run that audit before trusting any row you add.
 */
#include "pharos_catalogue.h"

#include <stddef.h>
#include <string.h>

const char *pcat_cat_label(pcat_cat_t c)
{
    switch (c) {
    case PCAT_CAMERA:  return "CAMERAS";
    case PCAT_TRACKER: return "TRACKERS";
    case PCAT_LEAK:    return "LEAKS";
    case PCAT_DRONE:   return "DRONES";
    case PCAT_ATTACK:  return "ATTACKS";
    case PCAT_TOOL:    return "TOOLS";
    default:           return "";
    }
}

const char *pcat_cat_phrase(pcat_cat_t c)
{
    switch (c) {
    case PCAT_CAMERA:  return "a camera";
    case PCAT_TRACKER: return "a tracker";
    case PCAT_LEAK:    return "a device leaking names";
    case PCAT_DRONE:   return "a drone";
    case PCAT_ATTACK:  return "an attack";
    case PCAT_TOOL:    return "somebody's tooling";
    default:           return "something";
    }
}

/* ---- the table --------------------------------------------------------
 *
 * Read the name column as what the device will SAY. It is written the way a
 * person would say it out loud, and it carries the whole claim: where the
 * grade is MEDIUM the name is hedged in words rather than in a footnote
 * nobody reads.
 */
#define S(nm, a, b, c, cat, conf, src, reg) \
    { nm, { 0x##a, 0x##b, 0x##c }, cat, conf, src, reg }

static const pcat_sig_t k_sig[] = {
    /* --- body cameras -------------------------------------------------
     * Axon holds exactly ONE assignment and makes essentially one kind of
     * thing, which is the cleanest HIGH in the table. */
    S("Axon body camera",        00,25,DF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axon Enterprise, Inc."),
    S("Digital Ally body cam",   00,23,BD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Digital Ally, Inc."),
    S("WatchGuard body cam",     00,1D,96, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "WatchGuard Video"),

    /* --- automatic plate readers --------------------------------------
     * One assignment, one business. Worth noting against the rival
     * project's published audit, which found exactly one of forty-nine
     * prefixes it labelled "Flock" was registered to Flock: this is that
     * one, and the other forty-eight are not here because they are not
     * Flock's. */
    S("Flock plate reader",      B4,1E,52, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Flock Safety"),

    /* --- fixed cameras ------------------------------------------------ */
    S("Verkada camera",          E0,A7,00, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Verkada Inc"),
    S("Arlo camera",             48,62,64, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Arlo camera",             A4,11,62, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Arlo camera",             FC,9C,98, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Wyze camera",             2C,AA,8E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             7C,78,B2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             80,48,2C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             D0,3F,27, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             F0,C8,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Reolink camera",          EC,71,DB, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Reolink Innovation Limited"),
    S("Axis camera",             00,40,8C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             AC,CC,8E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             B8,A4,4F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             E8,27,25, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),

    /* --- fixed cameras, the rest of the registry ----------------------
     *
     * ADDED 2026-12-23, EVERY ROW CUT FROM THE IEEE REGISTRY BY REGISTRANT.
     * Not typed: a script read oui.csv, took every 24-bit block the registry
     * gives to the company named in the last column, and wrote the row. So
     * the registrant string is the registry's own spelling, oddities and
     * all ("TECHNOLOGYCO.,LTD"), and tools/check_catalogue.py agrees with
     * it by construction.
     *
     * Who is here: companies whose radios are cameras and the recorders
     * they plug into. "Hikvision camera" on the glass may be the recorder
     * in the cupboard and not the lens on the wall; either way it is a
     * surveillance installation, which is the claim.
     *
     * Who is NOT here, on purpose: a company that owns a camera brand and
     * makes a hundred other things on the same blocks (Amazon, Google,
     * TP-Link, Anker). Blink is here only on the blocks the registry gives
     * to "Blink by Amazon". test_catalogue.c holds the look-alikes as
     * addresses that must not match. */
    S("Hikvision camera",          00,BC,99, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          04,03,12, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          04,EE,CD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          08,3B,C1, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          08,54,11, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          08,A1,89, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          08,CC,81, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          0C,75,D2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          10,12,FB, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          18,68,CB, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          18,80,25, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          24,0F,9B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          24,28,FD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          24,32,AE, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          24,48,45, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          28,57,BE, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          2C,A5,9C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          34,09,62, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          3C,1B,F8, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          40,AC,BF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          40,B5,70, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          44,19,B6, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          44,47,CC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          44,A6,42, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          48,78,5B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          4C,1F,86, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          4C,62,DF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          4C,BD,8F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          4C,F5,DC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          50,E5,38, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          54,8C,81, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          54,C4,15, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          58,03,FB, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          58,50,ED, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          5C,34,5B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          64,DB,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          68,6D,BC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          74,3F,C2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          80,48,9F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          80,7C,62, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          80,BE,AF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          80,F5,AE, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          84,94,59, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          84,9A,40, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          88,DE,39, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          8C,22,D2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          8C,E7,48, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          94,E1,AC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          98,8B,0A, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          98,9D,E5, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          98,DF,82, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          98,F1,12, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A0,FF,0C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A4,14,37, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A4,29,02, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A4,4B,D9, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A4,A4,59, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          A4,D5,C2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          AC,B9,2F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          AC,CB,51, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          B0,FF,0D, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          B4,71,7E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          B4,A3,82, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          BC,5E,33, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          BC,9B,5E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          BC,AD,28, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          BC,BA,C2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          C0,51,7E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          C0,56,E3, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          C0,6D,ED, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          C4,2F,90, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          C8,A7,02, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          CC,13,F3, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          D4,E8,53, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          DC,07,F8, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          DC,D2,6A, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          E0,BA,AD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          E0,CA,3C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          E0,DF,13, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          E4,D5,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          E8,A0,ED, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          EC,A9,71, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          EC,C8,9C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          F8,4D,FC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          FC,9F,FD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hangzhou Hikvision Digital Technology Co.,Ltd."),
    S("Hikvision camera",          24,B1,05, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Prama Hikvision India Private Limited"),
    S("Hikvision camera",          BC,29,78, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Prama Hikvision India Private Limited"),
    S("Dahua camera",              08,ED,ED, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              14,A7,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              24,52,6A, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              38,AF,29, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              3C,E3,6B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              3C,EF,8C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              4C,11,BF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              5C,F5,1A, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              64,FD,29, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              6C,1C,71, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              74,C9,29, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              8C,E9,B4, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              90,02,A9, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              98,F9,CC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              9C,14,63, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              A0,BD,1D, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              B4,4C,3B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              BC,32,5F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              C0,39,5A, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              C4,AA,C4, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              D4,43,0E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              E0,2E,FE, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              E0,50,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              E4,24,6C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              F4,B1,C2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              FC,5F,49, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              FC,B6,9D, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Dahua Technology Co., Ltd."),
    S("Dahua camera",              30,DD,AA, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ZHEJIANG DAHUA TECHNOLOGYCO.,LTD"),
    S("Dahua camera",              40,12,33, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ZHEJIANG DAHUA TECHNOLOGYCO.,LTD"),
    S("Dahua camera",              40,7A,A4, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ZHEJIANG DAHUA TECHNOLOGYCO.,LTD"),
    S("Dahua camera",              4C,99,E8, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ZHEJIANG DAHUA TECHNOLOGYCO.,LTD"),
    S("Dahua camera",              F8,CE,07, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ZHEJIANG DAHUA TECHNOLOGYCO.,LTD"),
    S("Uniview camera",            14,BA,88, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Uniview Technologies Co.,Ltd."),
    S("Uniview camera",            6C,F1,7E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Uniview Technologies Co.,Ltd."),
    S("Uniview camera",            88,26,3F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Uniview Technologies Co.,Ltd."),
    S("Uniview camera",            C4,79,05, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Uniview Technologies Co.,Ltd."),
    S("Uniview camera",            48,EA,63, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Zhejiang Uniview Technologies Co., Ltd."),
    S("Tiandy camera",             3C,DA,6D, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Tiandy Technologies Co.,LTD"),
    S("Tiandy camera",             BC,51,6C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Tiandy Technologies Co.,LTD"),
    S("Tiandy camera",             E4,E6,6C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Tiandy Technologies Co.,LTD"),
    S("Hanwha camera",             44,B4,23, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "HANWHA VISION VIETNAM COMPANY LIMITED"),
    S("Hanwha camera",             E4,30,22, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Hanwha Vision VietNam"),
    S("Vivotek camera",            00,02,D1, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Vivotek, Inc."),
    S("Mobotix camera",            00,03,C5, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Mobotix AG"),
    S("i-PRO camera",              D4,2D,C5, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "i-PRO Co., Ltd."),
    S("INSTAR camera",             10,D1,DC, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "INSTAR Deutschland GmbH"),
    S("Amcrest camera",            00,65,1E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Amcrest Technologies"),
    S("Amcrest camera",            9C,8E,CD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Amcrest Technologies"),
    S("Amcrest camera",            A0,60,32, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Amcrest Technologies"),
    S("Lorex camera",              00,1F,54, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Lorex Technology Inc."),
    S("Swann camera",              BC,51,FE, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Swann communications Pty Ltd"),
    S("Blink camera",              3C,A0,70, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("Blink camera",              70,AD,43, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("Blink camera",              74,13,48, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("Blink camera",              74,AB,93, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("Blink camera",              C8,19,D8, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("Blink camera",              F0,74,C1, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Blink by Amazon"),
    S("YI camera",                 58,70,C6, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Shanghai Xiaoyi Technology Co., Ltd."),

    /* --- cameras that are carried or driven about ---------------------
     * Not fixed to a place: an action camera, a camera on a gimbal, the
     * camera behind a windscreen. A parked car with one of these is
     * recording the pavement beside it. */
    S("GoPro camera",              04,57,47, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",              24,74,F7, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",              AC,04,AA, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",              D4,32,60, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",              D8,96,85, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("Insta360 camera",           F0,55,82, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arashi Vision Inc."),
    S("DJI Osmo camera",           20,1F,55, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "DJI Osmo Technology Co., Ltd."),
    S("DJI Osmo camera",           AC,61,1E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "DJI Osmo Technology Co., Ltd."),
    S("Pro-Vision camera",         9C,83,BF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "PRO-VISION, Inc."),
    S("70mai dash camera",         44,27,F3, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "70mai Co.,Ltd."),
    S("70mai dash camera",         B8,59,C8, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "70mai Co.,Ltd."),
    S("BlackVue dash camera",      00,25,42, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Pittasoft"),
    S("Thinkware dash camera",     00,1F,4F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Thinkware Co. Ltd."),

    /* --- acoustic -----------------------------------------------------
     * No lens, and unambiguously part of the same street furniture. The
     * NAME says what it is; the category only decides which counter it
     * lands in. */
    S("ShotSpotter sensor",      D4,11,D6, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ShotSpotter, Inc."),

    /* --- MEDIUM: the block is right, the PRODUCT is an inference -------
     *
     * Genetec is a software company that also ships appliances; a radio on
     * its block is very likely part of a surveillance installation and is
     * not necessarily a camera. Meta holds thirteen assignments spanning
     * smart glasses, headsets and video-calling screens. In both cases the
     * honest claim is the company, so the company is what the name says. */
    S("Genetec security kit",    00,BF,15, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Genetec Inc."),
    S("Genetec security kit",    0C,BF,15, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Genetec Inc."),
    S("Meta device, glasses?",  48,05,60, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  78,C4,FA, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  84,57,F7, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  94,F9,29, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  B4,17,A8, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  CC,A1,74, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",  D4,D6,59, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("GoPro camera",            04,41,69, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",            D4,D9,19, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",            F4,DD,9E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),

    /* --- MEDIUM, the rest ---------------------------------------------
     *
     * The same rule as above: the block is the company's, the product is
     * an inference, and the NAME carries the doubt (test_catalogue.c
     * refuses a MEDIUM row that states its product flatly).
     *
     * Ring sells doorbells and cameras and also a chime and an alarm
     * keypad. EZVIZ sells cameras and also locks and plugs. Luxottica's
     * radios are smart glasses and one model of those has no camera. Snap's
     * are camera glasses, mostly. The "kit" rows are companies whose
     * product is a security installation and not necessarily a lens. */
    S("Ring device, camera?",      00,B4,63, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      18,7F,88, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      24,2B,D6, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      34,3E,A4, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      50,E4,67, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      54,E0,19, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      5C,47,5E, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      64,9A,63, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      90,48,6C, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      9C,76,13, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      AC,9F,C3, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      C4,DB,AD, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("Ring device, camera?",      CC,3B,FB, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Ring LLC"),
    S("EZVIZ device, camera?",     08,53,B1, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     0C,A6,4C, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     20,BB,BC, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     34,C6,DD, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     38,F2,5D, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     54,D6,0D, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     58,8F,CF, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     64,24,4D, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     64,F2,FB, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     78,A6,A0, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     78,C1,AE, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     94,EC,13, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     AC,1C,26, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     EC,97,E0, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     F4,70,18, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("EZVIZ device, camera?",     FC,24,22, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Hangzhou Ezviz Software Co.,Ltd."),
    S("Rhombus security kit",      CC,47,BD, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Rhombus Systems"),
    S("Avigilon security kit",     70,1A,D5, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Avigilon Alta"),
    S("Bosch security kit",        00,04,63, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Bosch Security Systems"),
    S("Bosch security kit",        00,01,31, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Bosch Security Systems, Inc."),
    S("SimpliSafe security kit",   F8,51,28, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "SimpliSafe"),
    S("Neology plate reader?",     00,17,3D, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Neology"),
    S("Meta device, glasses?",     50,99,03, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",     80,F3,EF, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",     88,25,08, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",     C0,DD,8A, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",     D0,B3,C2, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device, glasses?",     F4,4E,35, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Luxottica glasses, camera?",98,59,49, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "LUXOTTICA GROUP S.P.A."),
    S("Luxottica glasses, camera?",38,47,12, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Luxottica Tristar (Dongguan) Optical Co.,Ltd"),
    S("Luxottica glasses, camera?",80,AA,1C, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Luxottica Tristar (Dongguan) Optical Co.,Ltd"),
    S("Vuzix glasses, camera?",    98,DA,92, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Vuzix Corporation"),
    S("Snap device, glasses?",     98,A4,0E, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Snap, Inc."),

    /* --- drones -------------------------------------------------------
     *
     * A DRONE IS NAMED HERE BY THE MAKER OF ITS RADIO, AND BY NOTHING ELSE.
     *
     * Nothing in this firmware decodes Remote ID yet, so there is no
     * serial number, no height and no pilot position behind these rows:
     * only "a radio registered to a company that makes drones is in
     * range". That radio may be the aircraft or the controller in
     * somebody's hands, flying or sitting in a bag. The words on the card
     * (ph_explain_for) say exactly that and no more.
     *
     * Skydio makes aircraft and their controllers and nothing else: HIGH.
     * DJI's main company also makes microphones and handheld cameras, and
     * Parrot spent a decade making car kits and headphones on the same
     * registrant: MEDIUM, and the name asks. DJI's gimbal company is a
     * separate registrant and is not here. */
    S("Skydio drone",              38,1D,14, PCAT_DRONE,  PH_CONF_HIGH, PH_SRC_IEEE, "Skydio Inc."),
    S("DJI device, drone?",        04,A8,5A, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        0C,9A,E6, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        34,D2,62, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        48,1C,B9, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        4C,43,F6, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        58,B8,58, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        60,60,1F, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        88,29,85, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        8C,58,23, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        E4,7A,2C, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "SZ DJI TECHNOLOGY CO.,LTD"),
    S("DJI device, drone?",        34,91,F0, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "DJI BAIWANG TECHNOLOGY CO LTD"),
    S("DJI device, drone?",        9C,5A,8A, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "DJI BAIWANG TECHNOLOGY CO LTD"),
    S("DJI device, drone?",        C8,A1,62, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "DJI BAIWANG TECHNOLOGY CO LTD"),
    S("DJI device, drone?",        EC,72,F7, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "DJI BAIWANG TECHNOLOGY CO LTD"),
    S("Parrot device, drone?",     00,12,1C, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "PARROT SA"),
    S("Parrot device, drone?",     00,26,7E, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "PARROT SA"),
    S("Parrot device, drone?",     90,03,B7, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "PARROT SA"),
    S("Parrot device, drone?",     90,3A,E6, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "PARROT SA"),
    S("Parrot device, drone?",     A0,14,3D, PCAT_DRONE,  PH_CONF_MED,  PH_SRC_IEEE, "PARROT SA"),
};

#undef S

const pcat_sig_t *pcat_table(unsigned *count)
{
    if (count) {
        *count = (unsigned)(sizeof(k_sig) / sizeof(k_sig[0]));
    }
    return k_sig;
}

/* ---- this board's own chip --------------------------------------------
 *
 * THE GUARD THAT STOPS A PHAROS REPORTING A PHAROS.
 *
 * Espressif holds 374 OUI assignments and this device is built on one of
 * them. Any rule that matched an Espressif prefix - even indirectly, via a
 * label naming some vendor who happens to build on ESP32 - would make every
 * development board in the room read as surveillance hardware, including the
 * one in the operator's own hand.
 *
 * This is not hypothetical. The comparable project shipped `BC:DD:C2`
 * labelled "Arlo" for several releases; that block is registered to
 * Espressif, so every ESP32 in range read as a covert camera and no real
 * Arlo was ever matched, because none of Arlo's three actual blocks were in
 * their table. All three are in this one, and this function is why the
 * mistake cannot be made here quietly: test_catalogue.c runs every row
 * through it.
 *
 * The check is a prefix test against the blocks this product could plausibly
 * ship on rather than all 374, because the list that matters is the one a
 * Pharos can actually transmit from - and it costs nothing to be generous. */
bool pcat_is_own_chip(const uint8_t oui[3])
{
    if (!oui) {
        return false;
    }
    /* Espressif blocks seen on this hardware family, from the IEEE registry.
     * Not exhaustive over all 374 - exhaustive over the ones a board like
     * this is built from, plus the two the reference designs use. */
    static const uint8_t k_own[][3] = {
        { 0x24, 0x0A, 0xC4 }, { 0x30, 0xAE, 0xA4 }, { 0x7C, 0xDF, 0xA1 },
        { 0x84, 0xF7, 0x03 }, { 0x8C, 0xAA, 0xB5 }, { 0xA0, 0x76, 0x4E },
        { 0xAC, 0x67, 0xB2 }, { 0xB4, 0xE6, 0x2D }, { 0xBC, 0xDD, 0xC2 },
        { 0xC8, 0xF0, 0x9E }, { 0xD8, 0xA0, 0x1D }, { 0xDC, 0x54, 0x75 },
        { 0xE8, 0x9F, 0x6D }, { 0xEC, 0x62, 0x60 }, { 0xF0, 0x08, 0xD1 },
        { 0x48, 0x27, 0xE2 }, { 0x34, 0x85, 0x18 }, { 0x08, 0x3A, 0x8D },
    };
    for (unsigned i = 0; i < sizeof(k_own) / sizeof(k_own[0]); i++) {
        if (memcmp(oui, k_own[i], 3) == 0) {
            return true;
        }
    }
    return false;
}

const pcat_sig_t *pcat_lookup(const uint8_t mac[6])
{
    if (!mac) {
        return NULL;
    }
    /* A LOCALLY ADMINISTERED ADDRESS CAN NEVER MATCH A REGISTRY CLAIM.
     *
     * Bit 1 of the first byte means the device chose the address itself, so
     * the IEEE never assigned it to anybody and no row here can be true of
     * it. Phones randomise constantly; without this guard a randomised
     * address that happened to collide with a vendor prefix would be
     * reported, confidently and by name, as that vendor's camera. The OUI
     * audit found a row with this bit set already set in the roster's own
     * table - DA:A1:19 - so it is not a theoretical failure either. */
    if (mac[0] & 0x02u) {
        return NULL;
    }
    for (unsigned i = 0; i < sizeof(k_sig) / sizeof(k_sig[0]); i++) {
        if (memcmp(mac, k_sig[i].oui, 3) == 0) {
            return &k_sig[i];
        }
    }
    return NULL;
}
