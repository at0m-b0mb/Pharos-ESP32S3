/* Pharos - LUMEN tokens, as arithmetic.
 *
 * Deliberately free of LVGL and of ESP-IDF so that the layout can be proved on
 * a laptop. "Does this string fit on a circle" is a question with an exact
 * answer, and finding it out by flashing a device and photographing the glass
 * is how the old dial shipped with SENTINEL written through its own headline.
 */
#include <string.h>
#include "pharos_style.h"

const int16_t PS_TYPE_PX[PS_TYPE_N] = {
    [PS_TYPE_MICRO]  = 14,
    [PS_TYPE_LABEL]  = 16,
    [PS_TYPE_BODY]   = 20,
    [PS_TYPE_TITLE]  = 28,
    [PS_TYPE_HERO]   = 36,
    [PS_TYPE_METRIC] = 48,
};

int16_t ps_text_w(ps_type_t t, unsigned chars)
{
    if (t >= PS_TYPE_N) {
        return 0;
    }
    return (int16_t)(PS_EM_W(PS_TYPE_PX[t]) * (int)chars);
}

ps_type_t ps_fit(unsigned chars, int16_t dy, int16_t r)
{
    /* Largest first: the caller wants the biggest that fits, not the first
     * that does. */
    for (int t = PS_TYPE_METRIC; t >= PS_TYPE_MICRO; t--) {
        const int16_t w = ps_text_w((ps_type_t)t, chars);
        const int16_t h = PS_TYPE_PX[t];
        if (pr_text_fits(w, h, dy, r)) {
            return (ps_type_t)t;
        }
    }
    return PS_TYPE_N;
}

unsigned ps_capacity_at(ps_type_t t, int16_t dx, int16_t dy, int16_t r)
{
    if (t >= PS_TYPE_N) {
        return 0;
    }
    const int16_t h = PS_TYPE_PX[t];
    /* The chord at the FAR edge of the text box is what clips it, so measure
     * at whichever of the two edges is further from centre. A line of text
     * below the middle is clipped by its own bottom edge, not its baseline -
     * getting this backwards is what lets a descender escape the glass. */
    const int16_t dy_far = (dy >= 0) ? (int16_t)(dy + h / 2) : (int16_t)(dy - h / 2);
    const int16_t half = pr_chord_halfwidth(r, dy_far);
    if (half <= 0) {
        return 0;
    }
    /* A box centred off the axis reaches |dx| further on one side than the
     * other, so the tight side is what it has to fit in. */
    const int16_t ax = (dx < 0) ? (int16_t)(-dx) : dx;
    if (half <= ax) {
        return 0;
    }
    const int16_t avail = (int16_t)(half - ax);
    const int16_t cw = PS_EM_W(PS_TYPE_PX[t]);
    if (cw <= 0) {
        return 0;
    }
    return (unsigned)((avail * 2) / cw);
}

unsigned ps_capacity(ps_type_t t, int16_t dy, int16_t r)
{
    return ps_capacity_at(t, 0, dy, r);
}

uint32_t ps_tint(uint32_t rgb, uint8_t pct)
{
    if (pct > 100u) {
        pct = 100u;
    }
    const uint32_t r = (rgb >> 16) & 0xFFu;
    const uint32_t g = (rgb >> 8) & 0xFFu;
    const uint32_t b = rgb & 0xFFu;
    /* Mix towards black. On an AMOLED the bottom of a channel has very few
     * levels, so a tint below about 12% bands visibly across a 300 px disc -
     * the callers that want "barely there" should use opacity on a solid fill
     * instead of asking for a darker colour. */
    const uint32_t rr = (r * pct) / 100u;
    const uint32_t gg = (g * pct) / 100u;
    const uint32_t bb = (b * pct) / 100u;
    return (rr << 16) | (gg << 8) | bb;
}

uint32_t ps_score_colour(int score)
{
    /* The same four thresholds the engines score against, so that the colour
     * changes at the point the WORD changes. A palette whose boundaries sat
     * anywhere else would show an amber screen saying QUIET. */
    if (score >= 80) {
        return PS_BAD;
    }
    if (score >= 60) {
        return PS_HIGH;
    }
    if (score >= 35) {
        return PS_WARN;
    }
    return PS_GOOD;
}

uint32_t ps_alert_colour(uint8_t alert)
{
    switch (alert) {
    case 0:  return PS_GOOD;
    case 1:  return PS_WARN;
    case 2:  return PS_HIGH;
    default: return PS_BAD;
    }
}

bool ps_touchable(int16_t w, int16_t h)
{
    return w >= PS_TOUCH_MIN && h >= PS_TOUCH_MIN;
}

int16_t ps_chip_w(unsigned n)
{
    if (n == 0u) {
        return 0;
    }
    /* Chips sit on one line at PS_Y_CHIPS, so the room they have is the chord
     * there - not the screen width. Forgetting that is how a fourth chip ends
     * up half off the glass on a circle that looked fine as a rectangle. */
    const int16_t half = pr_chord_halfwidth(PS_INNER_R, PS_Y_CHIPS + PS_CARD_GAP);
    const int16_t avail = (int16_t)(half * 2 - 8);
    const int16_t gaps = (int16_t)(PS_CARD_GAP * (int)(n - 1u));
    const int16_t w = (int16_t)((avail - gaps) / (int)n);

    /* A chip has to hold its label. Four capitals at PS_TYPE_LABEL is the
     * shortest useful family name (RATE, SHAPE...), and below that the chip
     * is a coloured smudge that means nothing without the manual - which is
     * the exact failure the labelled pips were introduced to fix. Say no
     * instead, and let the caller draw fewer. */
    const int16_t min = (int16_t)(ps_text_w(PS_TYPE_LABEL, 5) + 10);
    return (w >= min) ? w : (int16_t)0;
}

uint32_t ps_tone_verdict_colour(pharos_tone_t t)
{
    switch (t) {
    case PHAROS_TONE_GOOD: return PS_GOOD;
    case PHAROS_TONE_WARN: return PS_WARN;
    case PHAROS_TONE_BAD:  return PS_BAD;
    /* NEUTRAL, DIM and LIMIT are chrome: they carry no verdict and take their
     * ink from the theme. LIMIT in particular is the instrument talking about
     * ITSELF, and giving it a verdict colour is what this returns 0 to
     * prevent. */
    default:               return 0u;
    }
}

int16_t ps_gauge_tick(uint8_t pct)
{
    if (pct > 100u) {
        pct = 100u;
    }
    return (int16_t)((PS_GAUGE_SWEEP * (int)pct) / 100);
}

unsigned ps_utf8_floor(const char *s, unsigned n)
{
    if (!s) {
        return 0;
    }
    /* A continuation byte is 10xxxxxx. Standing on one means the cut is
     * inside a character: step back to its first byte. */
    while (n > 0u && (((unsigned char)s[n]) & 0xC0u) == 0x80u) {
        n--;
    }
    return n;
}

static bool ts_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

void ps_typeset(const char *in, char *out, unsigned outsz)
{
    if (!out || outsz == 0u) {
        return;
    }
    out[0] = '\0';
    if (!in) {
        return;
    }
    unsigned o = 0;
    for (unsigned i = 0; in[i]; ) {
        const char *put = NULL;
        unsigned take = 1;
        if (in[i] == ' ' && in[i + 1] == '-' && in[i + 2] == ' ') {
            put = " \xC2\xB7 ";      /* U+00B7 */
            take = 3;
        } else if (in[i] == '.' && in[i + 1] == '.' && in[i + 2] == '.') {
            put = "\xE2\x80\xA6";    /* U+2026 */
            take = 3;
        } else if (in[i] == '\'' && i > 0u && ts_letter(in[i - 1]) &&
                   ts_letter(in[i + 1])) {
            put = "\xE2\x80\x99";    /* U+2019 */
        }
        if (put) {
            const unsigned n = (unsigned)strlen(put);
            if (o + n >= outsz) {
                break;
            }
            memcpy(out + o, put, n);
            o += n;
        } else {
            /* One whole character of the source, however many bytes. */
            unsigned n = 1;
            while ((((unsigned char)in[i + n]) & 0xC0u) == 0x80u) {
                n++;
            }
            if (o + n >= outsz) {
                break;
            }
            memcpy(out + o, in + i, n);
            o += n;
            take = n;
        }
        i += take;
    }
    out[o] = '\0';
}

unsigned ps_wrap(const char *s, unsigned cap, char *out, unsigned nlines,
                 unsigned linesz)
{
    if (!out || !nlines || linesz < 4u) {
        return 0;
    }
    for (unsigned i = 0; i < nlines; i++) {
        out[i * linesz] = '\0';
    }
    if (!s || !*s) {
        return 0;
    }
    unsigned max = (cap < linesz - 1u) ? cap : linesz - 1u;
    if (max == 0u) {
        return 0;
    }

    const char *p = s;
    unsigned used = 0;
    while (*p && used < nlines) {
        while (*p == ' ') {
            p++;
        }
        if (!*p) {
            break;
        }
        const unsigned len = (unsigned)strlen(p);
        unsigned cut = max;
        if (len <= max) {
            cut = len;
        } else {
            /* The last space at or before the limit. A word longer than the
             * line is cut where it must be - better a split word than a line
             * that runs off a circle. */
            while (cut > 0u && p[cut] != ' ') {
                cut--;
            }
            if (cut == 0u) {
                cut = ps_utf8_floor(p, max);
                if (cut == 0u) {
                    /* The line is narrower than one character is long. It
                     * still takes that character, whole: half of one is
                     * nothing a font can draw, and taking none would never
                     * end. */
                    cut = 1u;
                    while ((((unsigned char)p[cut]) & 0xC0u) == 0x80u &&
                           cut < linesz - 1u) {
                        cut++;
                    }
                }
            }
        }
        memcpy(out + used * linesz, p, cut);
        out[used * linesz + cut] = '\0';
        used++;
        p += cut;
    }

    while (*p == ' ') {
        p++;
    }
    if (*p && used > 0u) {
        /* Text remains and there are no lines left for it. Say so on the last
         * line rather than ending mid-sentence as if that were the end. */
        char *last = out + (used - 1u) * linesz;
        unsigned n = (unsigned)strlen(last);
        if (n + 2u > max) {
            n = ps_utf8_floor(last, (max >= 2u) ? (max - 2u) : 0u);
        }
        last[n] = '.';
        last[n + 1u] = '.';
        last[n + 2u] = '\0';
    }
    return used;
}

/* Lines a greedy fill needs at `cap`; 0 when a word is longer than a line or
 * the text has a run of spaces, which ps_wrap() alone knows how to cut. */
static unsigned lines_needed(const char *s, unsigned cap)
{
    unsigned lines = 0, at = 0;
    while (*s) {
        unsigned w = 0;
        while (s[w] && s[w] != ' ') {
            w++;
        }
        if (w == 0u || w > cap) {
            return 0;
        }
        if (lines == 0u || at + 1u + w > cap) {
            lines++;
            at = w;
        } else {
            at += 1u + w;
        }
        s += w;
        if (*s == ' ') {
            s++;
        }
    }
    return lines;
}

unsigned ps_wrap_even(const char *s, unsigned cap, char *out, unsigned nlines,
                      unsigned linesz)
{
    if (s && linesz >= 4u) {
        const unsigned max = (cap < linesz - 1u) ? cap : linesz - 1u;
        const unsigned need = lines_needed(s, max);
        if (need > 1u && need <= nlines) {
            cap = max;
            while (cap > 1u && lines_needed(s, cap - 1u) == need) {
                cap--;
            }
        }
    }
    return ps_wrap(s, cap, out, nlines, linesz);
}
