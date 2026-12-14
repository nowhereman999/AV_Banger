/* modem_rates.h - accepted MODEM n rates and Hayes/ITU CONNECT numerics (REV-17b).
 * Included by modem.c and avbmode.c (header-only so test_basic need not link modem.c). */
#ifndef AVB_MODEM_RATES_H
#define AVB_MODEM_RATES_H

/* Standard rates the MCS7715 (4800 = divisor 24) and Linux termios (B300..B115200) can set. */
static const int avb_modem_rates[] = {
    300, 600, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200
};

static inline int modem_is_rate(int baud)
{
    unsigned i;
    for (i = 0; i < sizeof avb_modem_rates / sizeof avb_modem_rates[0]; i++)
        if (avb_modem_rates[i] == baud) return 1;
    return 0;
}

/* Hayes / ITU-T V.250-style CONNECT numerics (ATV0). 0/2/3/4/8 stay OK / RING /
 * NO CARRIER / ERROR / NO ANSWER. 13 (often CONNECT 7200) is unused.
 * Changed in REV-17b: REV-17 used 1/13/21/31 for 600/9600/38400/115200. */
static inline int modem_connect_code(int baud)
{
    switch (baud) {
    case 300:    return 1;
    case 600:    return 9;
    case 1200:   return 5;
    case 2400:   return 10;
    case 4800:   return 11;
    case 9600:   return 12;
    case 19200:  return 16;
    case 38400:  return 17;
    case 57600:  return 18;
    case 115200: return 19;
    default:     return 1;
    }
}

/* Parse a MODEM / MODEM n line. Returns 0 if there is no rate (keep current speed),
 * a positive rate if n is accepted, -1 if the line is MODEM with a bad n,
 * -2 if it is not a MODEM word. */
static inline int modem_line_rate(const char *line)
{
    const char *s = line ? line : "";
    unsigned long v = 0;
    int digits = 0;
    while (*s == ' ' || *s == '\t') s++;
    if ((s[0] != 'M' && s[0] != 'm') || (s[1] != 'O' && s[1] != 'o') ||
        (s[2] != 'D' && s[2] != 'd') || (s[3] != 'E' && s[3] != 'e') ||
        (s[4] != 'M' && s[4] != 'm'))
        return -2;
    s += 5;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return 0;
    if (*s < '0' || *s > '9') return -1;
    while (*s >= '0' && *s <= '9') {
        v = v * 10ul + (unsigned long)(*s - '0');
        s++; digits++;
        if (digits > 7 || v > 10000000ul) return -1;
    }
    while (*s == ' ' || *s == '\t') s++;
    if (*s) return -1;
    if (!digits) return 0;
    return modem_is_rate((int)v) ? (int)v : -1;
}

#endif
