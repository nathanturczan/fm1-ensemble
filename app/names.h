/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* Which letters of a name are accidentals.
 *
 * Names reach the FM-1 as ASCII (docs/PROTOCOL.md): a chord's name as the host writes it ("Bb m7", "F# 7b9(b5)",
 * "Eb M7(add#11)") and an ensemble's name, with b and # standing in for the flat and the sharp. The screen draws the
 * signs themselves, so each b and # is read here for what it is. Nothing else is changed: the letters are drawn as
 * they came.
 *
 * NM_CHORD, a chord's name:
 *   - every # is a sharp;
 *   - a b is a flat after a note letter that starts a word (A to G; a to g too, for a host that writes lower case),
 *     and a second b after that one (B double flat): "Bb", "Gb/Bb", "Dbsus4", "Bbb";
 *   - a b is a flat before a degree: a digit ("m7b5", "7b9", "mb5", "b13") or a Roman numeral ("bVII");
 *   - any other b is a letter: "sub", "B", "Bdim", and a lower-case b that starts a word and is itself the note
 *     ("bb7" is B flat seventh, the first b the note).
 * NM_WORD, any other text (an ensemble's name, a message): only a word that is nothing but a note's name, a capital
 *   A to G with one or two of the same sign ("Bb", "F#", "Bb," or "(Eb)"), so "Abba", "Room #2", and "Sub Bass"
 *   stay as typed.
 * A word starts at the beginning, or after a space or one of / ( [ , - | */
#ifndef NAMES_H
#define NAMES_H

enum { NM_CHORD, NM_WORD };

static int nm_start(const char *s, unsigned i)
{
    char p;
    if (!i)
        return 1;
    p = s[i - 1u];
    return p == ' ' || p == '/' || p == '(' || p == '[' || p == ',' || p == '-' || p == '|';
}

static int nm_note(const char *s, unsigned i, unsigned mode)   /* a note letter that starts a word */
{
    char c = s[i];
    if (!nm_start(s, i))
        return 0;
    return (c >= 'A' && c <= 'G') || (mode == NM_CHORD && c >= 'a' && c <= 'g');
}

/* the character at s[i]: 0 as it is, -1 a flat, +1 a sharp */
static int nm_sign(const char *s, unsigned i, unsigned mode)
{
    char c = s[i], n;
    unsigned j = i, k;
    int after;
    if (c != 'b' && c != '#')
        return 0;
    while (j > 0u && s[j - 1u] == c && !nm_start(s, j - 1u))    /* back over the signs before this one */
        j--;
    after = j > 0u && nm_note(s, j - 1u, mode) && i - j < 2u;   /* the first or second sign after a note */
    if (mode == NM_WORD) {
        k = i + 1u;
        while (s[k] == c)
            k++;
        n = s[k];
        return after && k - j <= 2u && (!n || n == ' ' || n == ',' || n == '.' || n == ':' || n == ';' || n == ')'
                                        || n == ']' || n == '!' || n == '?' || n == '/' || n == '-')
                   ? (c == '#' ? 1 : -1)
                   : 0;
    }
    if (c == '#')
        return 1;
    if (after)
        return -1;
    k = i + 1u;
    if (s[k] == 'b' && !nm_start(s, i))      /* a double flat before a degree ("7bb5") */
        k++;
    n = s[k];
    if (n >= '1' && n <= '9')
        return -1;
    if (n == 'I' || n == 'V')
        return -1;
    if ((n == 'i' || n == 'v') && nm_start(s, i)) {   /* "bii", "bvi": only if the word is a numeral to its end */
        while (s[k] == 'i' || s[k] == 'v')
            k++;
        if (!s[k] || s[k] == ' ' || s[k] == '/' || s[k] == ')' || (s[k] >= '1' && s[k] <= '9'))
            return -1;
    }
    return 0;
}

#endif
