/*
 * Step 39: the keyboard guide's chord names, scales and key guesses.
 *   cc -O2 -I../main chord_test.c ../main/chord.c -o chord_test && ./chord_test
 */
#include "chord.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

static int fails;
static void check(bool ok, const char *what) { if (!ok) { printf("FAIL: %s\n", what); fails++; } }

static const char *name_of(int n, ...)          /* the chord for notes ..., ending -1 */
{
    static uint8_t vel[128];
    static char buf[24];
    memset(vel, 0, sizeof(vel));
    va_list a;
    va_start(a, n);
    for (; n >= 0; n = va_arg(a, int)) vel[n] = 100;
    va_end(a);
    chord_identify(vel, buf, sizeof(buf));
    return buf;
}
static void expect(const char *got, const char *want)
{
    char what[64];
    snprintf(what, sizeof(what), "wanted \"%s\", got \"%s\"", want, got);
    check(!strcmp(got, want), what);
}

int main(void)
{
    /* 1: triads, in root position and inverted */
    expect(name_of(60, 64, 67, -1), "C");
    expect(name_of(57, 60, 64, -1), "Am");
    expect(name_of(64, 67, 72, -1), "C/E");
    expect(name_of(55, 60, 64, -1), "C/G");
    expect(name_of(59, 62, 65, -1), "Bdim");
    expect(name_of(60, 64, 68, -1), "Caug");
    expect(name_of(62, 67, 69, -1), "Dsus4");
    expect(name_of(63, 67, 70, -1), "Eb");
    expect(name_of(66, 70, 73, -1), "F#");
    /* 2: the same notes, named by the bass */
    expect(name_of(60, 64, 67, 69, -1), "C6");
    expect(name_of(57, 60, 64, 67, -1), "Am7");
    expect(name_of(60, 62, 67, -1), "Csus2");
    expect(name_of(55, 60, 62, -1), "Gsus4");
    /* 3: sevenths and more, spread over octaves, doubled notes ignored */
    expect(name_of(43, 59, 62, 65, 67, -1), "G7");
    expect(name_of(48, 64, 71, 79, -1), "Cmaj7");
    expect(name_of(50, 53, 57, 60, 62, -1), "Dm7");
    expect(name_of(59, 62, 65, 69, -1), "Bm7b5");
    expect(name_of(48, 52, 58, -1), "C7");          /* no 5th */
    expect(name_of(48, 55, 62, 64, 70, -1), "C9");
    expect(name_of(47, 50, 53, 56, -1), "Bdim7");
    expect(name_of(50, 53, 56, 59, -1), "Ddim7");   /* symmetric: by the bass */
    /* 4: two notes, one, none, and notes with no name */
    expect(name_of(48, 55, -1), "C5");
    expect(name_of(48, 55, 60, -1), "C5");
    expect(name_of(55, 60, -1), "C5/G");
    expect(name_of(60, 64, -1), "maj 3rd");
    expect(name_of(60, 63, -1), "min 3rd");
    expect(name_of(60, 66, -1), "tritone");
    expect(name_of(60, -1), "");
    expect(name_of(60, 72, -1), "");
    expect(name_of(-1), "");
    expect(name_of(60, 61, 62, -1), "");
    /* 5: scales */
    check(scale_mask(0, SC_MAJOR) == 0xAB5, "C major");
    check(scale_mask(9, SC_MINOR) == scale_mask(0, SC_MAJOR), "A minor = C major's notes");
    check(scale_mask(9, SC_MIN_PENT) == ((1 << 9) | (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7)), "A minor pentatonic");
    check(scale_mask(4, SC_BLUES) == ((1 << 4) | (1 << 7) | (1 << 9) | (1 << 10) | (1 << 11) | (1 << 2)), "E blues");
    check(scale_mask(5, SC_OFF) == 0, "off");
    for (int s = 0; s < SC_COUNT; s++) check(scale_name(s)[0] && scale_short(s)[0], "every scale named");
    /* 6: key guesses */
    int r = -1, s = -1;
    int w[12] = { 0 };
    check(!scale_guess(w, -1, &r, &s), "no notes, no guess");
    int cmaj[12] = { 4, 0, 2, 0, 3, 1, 0, 3, 0, 1, 0, 1 };              /* C E G-heavy */
    check(scale_guess(cmaj, 0, &r, &s) && r == 0 && s == SC_MAJOR, "C major tune");
    int amin[12] = { 2, 0, 1, 0, 3, 0, 0, 1, 0, 5, 0, 1 };              /* A C E-heavy */
    check(scale_guess(amin, 9, &r, &s) && r == 9 && s == SC_MINOR, "A minor tune");
    int bass[12] = { 0 };                                               /* an E minor bass line: E E G A B D */
    bass[4] = 6; bass[7] = 2; bass[9] = 2; bass[11] = 3; bass[2] = 1;
    check(scale_guess(bass, 4, &r, &s) && r == 4 && s == SC_MINOR, "E minor bass line");
    int dmaj[12] = { 0 };                                               /* F# and C#: D major */
    dmaj[2] = 3; dmaj[6] = 2; dmaj[9] = 2; dmaj[1] = 1; dmaj[4] = 1;
    check(scale_guess(dmaj, 2, &r, &s) && r == 2 && s == SC_MAJOR, "D major tune");
    int one[12] = { 0 }; one[7] = 4;                                    /* one note, G, over and over */
    check(scale_guess(one, 7, &r, &s) && r == 7, "one note: its own key");
    printf("chord test: %s (%d failed)\n", fails ? "FAILED" : "all passed", fails);
    return fails != 0;
}
