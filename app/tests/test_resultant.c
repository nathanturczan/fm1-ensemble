/* SPDX-License-Identifier: MPL-2.0 */
/* acc_resultant against the vectors of app/tests/resultants.txt (the file's path is the one argument), and what it
 * does with three generators, with generators that share a factor, and with ones it cannot take. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../accomp/accomp.h"

static int fails;
#define CHECK(ok, ...) do { if (!(ok)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static unsigned series(const uint8_t *who, unsigned n, unsigned *out)   /* the distances between attacks */
{
    unsigned u, k = 0, last = 0;
    for (u = 1; u <= n; u++)
        if (u == n || who[u]) {
            out[k++] = u - last;
            last = u;
        }
    return k;
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "app/tests/resultants.txt", "r");
    char line[1024];
    uint8_t who[1024];
    unsigned got[1024], rows = 0, n, k, i;
    if (!f) {
        printf("FAIL no vector file\n");
        return 1;
    }
    while (fgets(line, sizeof line, f)) {
        unsigned a, b, want[1024], nw = 0;
        char kind, *p;
        int at = 0;
        if (line[0] == '#' || sscanf(line, "%u:%u %c%n", &a, &b, &kind, &at) < 3)
            continue;
        for (p = strtok(line + at, " \n"); p; p = strtok(0, " \n"))
            want[nw++] = (unsigned)atoi(p);
        n = acc_resultant(a, b, 0, kind == 'F', who, sizeof who);
        CHECK(n == (kind == 'F' ? a * a : a * b), "%u:%u %c: %u units", a, b, kind, n);
        k = series(who, n, got);
        CHECK(k == nw && !memcmp(got, want, nw * sizeof want[0]), "%u:%u %c: the series", a, b, kind);
        for (i = 0; i < k; i++)              /* (a resultant reads the same backwards) */
            CHECK(got[i] == got[k - 1u - i], "%u:%u %c: not a palindrome", a, b, kind);
        CHECK(who[0] == 3u, "%u:%u %c: both generators begin it", a, b, kind);
        rows++;
    }
    fclose(f);
    CHECK(rows == 39u, "%u rows of 39", rows);
    /* three generators: 5:3:2 over thirty units */
    n = acc_resultant(5, 3, 2, 0, who, sizeof who);
    k = series(who, n, got);
    {
        static const unsigned W[] = {2, 1, 1, 1, 1, 2, 1, 1, 2, 2, 1, 1, 2, 2, 1, 1, 2, 1, 1, 1, 1, 2};
        CHECK(n == 30u && k == sizeof W / sizeof W[0] && !memcmp(got, W, sizeof W), "5:3:2");
        CHECK(who[0] == 7u && who[15] == 3u && who[6] == 6u && who[10] == 5u, "5:3:2: who attacks");
    }
    /* a common factor: 6:4 is 3:2 on units twice as long; 4:2 is b's pulse, every other attack a's too */
    n = acc_resultant(6, 4, 0, 0, who, sizeof who);
    k = series(who, n, got);
    CHECK(n == 12u && k == 4u && got[0] == 4u && got[1] == 2u && got[2] == 2u && got[3] == 4u, "6:4");
    n = acc_resultant(4, 2, 0, 0, who, sizeof who);
    CHECK(n == 4u && who[0] == 3u && who[2] == 2u && !who[1] && !who[3], "4:2");
    n = acc_resultant(6, 4, 0, 1, who, sizeof who);
    CHECK(n == 36u, "6:4 with fractioning: %u units", n);
    for (i = 0, k = 0; i < n; i++)
        k += who[i] != 0u;
    CHECK(k == 16u, "6:4 with fractioning: %u attacks", k);
    /* refused: nothing, a not over b with fractioning, more units than there is room for */
    CHECK(!acc_resultant(0, 2, 0, 0, who, sizeof who) && !acc_resultant(3, 3, 0, 1, who, sizeof who)
          && !acc_resultant(2, 3, 0, 1, who, sizeof who) && !acc_resultant(9, 8, 7, 0, who, 503), "refused");
    CHECK(acc_resultant(9, 8, 7, 0, who, 504) == 504u, "9:8:7");
    printf("resultants: %u vectors, %d failures\n", rows, fails);
    return fails != 0;
}
