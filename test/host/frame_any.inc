/* A FRAME THAT IS RIGHT FAR ENOUGH IN TO REACH THE ARITHMETIC.
 *
 * Shared by test_frame.c and test/fuzz/fuzz.c. Pure noise is refused in the
 * first few bytes; random element ids almost never land on the dozen this
 * firmware reads. So: a real frame-control byte, addresses from a small
 * set (so that the same access point is met again), the fixed part there or
 * not or the wrong length, elements drawn mostly from the ids that matter
 * and dressed as RSN, WPA, WPS or a Pwnagotchi's JSON, lengths that lie,
 * handshake frames, and a check sequence that is sometimes missing.
 *
 * `xr` gives the next random number; the caller owns the seed. `cap` must be
 * at least 64. */
static size_t any_frame(uint8_t *b, size_t cap, uint32_t (*xr)(void))
{
    static const uint8_t fc0[] = { 0x80, 0x80, 0x80, 0x50, 0x50, 0x40, 0xc0, 0xa0,
                                   0xb0, 0xd0, 0x08, 0x88, 0x00, 0x10, 0xff, 0x48 };
    static const uint8_t ids[] = { 0, 0, 3, 37, 48, 76, 221, 221, 221, 222, 224, 1, 45, 255 };
    static const uint8_t vend[][4] = { { 0x00, 0x50, 0xf2, 0x04 }, { 0x00, 0x50, 0xf2, 0x01 },
                                       { 0x00, 0x0f, 0xac, 0x04 } };
    size_t n = 0;
    if (xr() % 12u == 0) { /* noise */
        n = xr() % (cap + 1u);
        for (size_t i = 0; i < n; i++) b[i] = (uint8_t)xr();
        return n;
    }
    b[n++] = fc0[xr() % sizeof(fc0)];
    b[n++] = (xr() % 4u) ? (uint8_t)(xr() & 0x4b) : (uint8_t)xr();
    b[n++] = (uint8_t)xr();
    b[n++] = (uint8_t)xr();
    for (unsigned a = 0; a < 3; a++) {
        const unsigned who = xr() % 5u;
        for (unsigned k = 0; k < 6; k++) {
            b[n++] = who == 0 ? 0xff : (uint8_t)(0x10 * who + (k == 5 ? xr() % 3u : k));
        }
    }
    b[n++] = (uint8_t)xr();
    b[n++] = (uint8_t)xr();
    const unsigned type = (b[0] >> 2) & 3u;
    if (type == 2u) {
        if (xr() % 2u) {
            static const uint8_t snap[8] = { 0xaa, 0xaa, 0x03, 0, 0, 0, 0x88, 0x8e };
            if (b[0] & 0x80) { b[n++] = 0; b[n++] = 0; }
            memcpy(b + n, snap, 8); n += 8;
            b[n++] = 2; b[n++] = 3; b[n++] = 0; b[n++] = 95;
            b[n++] = (xr() % 4u) ? 2 : (uint8_t)xr();
            static const uint16_t infos[] = { 0x008a, 0x010a, 0x13ca, 0x030a, 0x0000, 0x0082 };
            const uint16_t info = infos[xr() % 6u];
            b[n++] = (uint8_t)(info >> 8); b[n++] = (uint8_t)info;
        }
        const unsigned more = xr() % 160u;
        for (unsigned i = 0; i < more && n < cap - 4u; i++) b[n++] = (uint8_t)(xr() % 3u ? 0 : xr());
    } else {
        const unsigned st = b[0] >> 4;
        unsigned lead = 0;
        switch (xr() % 4u) {
        case 0: lead = 0; break;
        case 1: lead = 12; break;
        case 2: lead = (st == 8u || st == 5u) ? 12u : (st == 12u || st == 10u) ? 2u : 0u; break;
        default: lead = xr() % 14u; break;
        }
        for (unsigned i = 0; i < lead; i++) {
            b[n++] = (st == 13u && i < 4) ? (uint8_t)((const uint8_t[]){ 0, 4, 37, 3 })[i]
                   : (st == 11u && i < 4) ? (uint8_t)((const uint8_t[]){ 3, 0, 1, 0 })[i]
                   : (uint8_t)(xr() % 3u ? xr() % 4u : xr());
        }
        const unsigned count = xr() % 9u;
        for (unsigned e = 0; e < count && n + 2u < cap - 4u; e++) {
            const uint8_t id = (xr() % 5u) ? ids[xr() % sizeof(ids)] : (uint8_t)xr();
            uint8_t len;
            switch (xr() % 8u) {
            case 0: len = 0; break;
            case 1: len = 255; break;
            case 2: len = (uint8_t)(cap - 4u - n); break;
            case 3: len = 16; break;
            case 4: len = 24; break;
            default: len = (uint8_t)(xr() % 48u); break;
            }
            b[n++] = id;
            b[n++] = len;
            size_t at = n;
            for (unsigned k = 0; k < len && n < cap - 4u; k++) b[n++] = (uint8_t)xr();
            if (id == 221 && len >= 4 && at + 4 <= n) {
                memcpy(b + at, vend[xr() % 3u], 4);
                /* WPS attributes: type, length, text. */
                size_t w = at + 4;
                while (w + 4 < n && xr() % 6u) {
                    static const uint16_t attr[] = { 0x104a, 0x1044, 0x1021, 0x1023, 0x1024,
                                                     0x1057, 0x1008, 0x1011 };
                    const uint16_t t = attr[xr() % 8u];
                    const unsigned l = xr() % 12u;
                    b[w++] = (uint8_t)(t >> 8); b[w++] = (uint8_t)t;
                    b[w++] = 0; b[w++] = (uint8_t)l;
                    for (unsigned k = 0; k < l && w < n; k++) b[w++] = (uint8_t)('A' + xr() % 26u);
                }
            } else if ((id == 222 || id == 224) && len >= 12 && at + 12 <= n && xr() % 2u) {
                memcpy(b + at + xr() % 3u, "\"name\":\"", 8);
            } else if (id == 48 && len >= 20 && at + 20 <= n && xr() % 2u) {
                static const uint8_t rsn[20] = { 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f,
                                                 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0x80, 0 };
                memcpy(b + at, rsn, 20);
                b[at + 17] = (uint8_t)(1u + xr() % 9u);
            } else if (id == 3 && len == 1 && at < n) {
                b[at] = (uint8_t)(xr() % 16u);
            }
        }
    }
    /* The checksum, there or not. */
    const unsigned tail = (xr() % 10u) ? 4u : xr() % 4u;
    for (unsigned i = 0; i < tail && n < cap; i++) b[n++] = (uint8_t)(xr() % 2u ? 0x30 : xr());
    return n;
}
