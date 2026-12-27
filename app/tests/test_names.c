/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 fm1-ensemble contributors */
/* names.h by itself: which letters of a name are drawn as a flat or a sharp. Each case is a name and the same
 * name with every sign marked: '_' where a flat is drawn, '^' where a sharp is, the other characters as they are. */
#include <stdio.h>
#include <string.h>
#include "../names.h"

static int fails;

static void check(unsigned mode, const char *name, const char *want)
{
    char got[64];
    unsigned i;
    for (i = 0; name[i]; i++) {
        int a = nm_sign(name, i, mode);
        got[i] = a < 0 ? '_' : a > 0 ? '^' : name[i];
    }
    got[i] = 0;
    if (strcmp(got, want)) {
        printf("FAIL %s \"%s\": got \"%s\", want \"%s\"\n", mode == NM_CHORD ? "chord" : "word", name, got, want);
        fails++;
    }
}

int main(void)
{
    static const char *const CHORD[][2] = {
        /* roots */
        {"B", "B"}, {"Bb", "B_"}, {"Bbb", "B__"}, {"C##", "C^^"}, {"F#", "F^"}, {"A", "A"},
        {"Bbm7", "B_m7"}, {"Bb m7", "B_ m7"}, {"Ab m7", "A_ m7"}, {"F# 7", "F^ 7"},
        /* a b that is the note, a b that is the flat, a b in a word */
        {"Bm7b5", "Bm7_5"}, {"Bdim", "Bdim"}, {"Bbdim", "B_dim"}, {"B dim", "B dim"}, {"Bb dim", "B_ dim"},
        {"Dbsus4", "D_sus4"}, {"Cadd9", "Cadd9"}, {"Csub", "Csub"}, {"Cdom7", "Cdom7"}, {"N.C.", "N.C."},
        {"E M7(add6)", "E M7(add6)"}, {"Bb M7(add6/9)", "B_ M7(add6/9)"},
        /* degrees */
        {"Ab7#11", "A_7^11"}, {"F#m7b5", "F^m7_5"}, {"Ebmaj7#11", "E_maj7^11"}, {"C7b9#9", "C7_9^9"},
        {"C 7b9(b5)", "C 7_9(_5)"}, {"G 13b5(b9)", "G 13_5(_9)"}, {"D mb5", "D m_5"}, {"A m11b5", "A m11_5"},
        {"Eb M7(add#11)", "E_ M7(add^11)"}, {"Db M7(add#11/6)", "D_ M7(add^11/6)"}, {"F# 7#5(#9)", "F^ 7^5(^9)"},
        {"Gb 9#5(b5)", "G_ 9^5(_5)"}, {"C7bb5", "C7__5"}, {"C(addb9)", "C(add_9)"}, {"b9", "_9"}, {"#11", "^11"},
        {"Bb13", "B_13"}, {"G13b9", "G13_9"}, {"G 13b9", "G 13_9"}, {"G13#9", "G13^9"}, {"Bbb5", "B__5"}, {"7 alt.", "7 alt."}, {"Ab m(Maj7)", "A_ m(Maj7)"},
        /* slash chords */
        {"Gb/Bb", "G_/B_"}, {"A/C#", "A/C^"}, {"Bbm7/Eb", "B_m7/E_"}, {"C/B", "C/B"}, {"C/Bb", "C/B_"},
        /* Roman numerals */
        {"bVII", "_VII"}, {"bIII7", "_III7"}, {"bii", "_ii"}, {"#IV", "^IV"}, {"bias", "bias"},
        /* lower case, should a host write it */
        {"bb", "b_"}, {"bb7", "b_7"}, {"eb m7", "e_ m7"}, {"f#m7b5", "f^m7_5"}, {"b", "b"}, {"bdim", "bdim"},
        {"ab/eb", "a_/e_"}, {"cadd9", "cadd9"}, {"abb", "a__"},
        {"", ""},
    };
    static const char *const WORD[][2] = {
        {"Bb", "B_"}, {"F#", "F^"}, {"Bbb", "B__"}, {"C##", "C^^"}, {"BOTTOM Bb", "BOTTOM B_"},
        {"BOTTOM F#", "BOTTOM F^"}, {"BOTTOM B", "BOTTOM B"}, {"Bb Blues Band", "B_ Blues Band"},
        {"Trio in Eb, live", "Trio in E_, live"}, {"(Ab)", "(A_)"}, {"Abba", "Abba"}, {"Room #2", "Room #2"},
        {"Sub Bass", "Sub Bass"}, {"Bbop", "Bbop"}, {"LA Laptop Orchestra", "LA Laptop Orchestra"},
        {"Club B", "Club B"}, {"bb", "bb"}, {"Web", "Web"}, {"C#m", "C#m"}, {"E.PIANO 1", "E.PIANO 1"},
        {"Bbbb", "Bbbb"}, {"A#1", "A#1"}, {"JOIN Db", "JOIN D_"}, {"#1 Band", "#1 Band"},
        {"", ""},
    };
    unsigned i;
    for (i = 0; i < sizeof CHORD / sizeof CHORD[0]; i++)
        check(NM_CHORD, CHORD[i][0], CHORD[i][1]);
    for (i = 0; i < sizeof WORD / sizeof WORD[0]; i++)
        check(NM_WORD, WORD[i][0], WORD[i][1]);
    if (fails) {
        printf("names: %d failed\n", fails);
        return 1;
    }
    printf("names: %u cases passed\n", (unsigned)(sizeof CHORD / sizeof CHORD[0] + sizeof WORD / sizeof WORD[0]));
    return 0;
}
