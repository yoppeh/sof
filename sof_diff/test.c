/**
 * @file test.c
 * @author Warren Mann (warren@nonvol.io)
 * @brief Tests for sof_diff.c.
 * @details Usage: test. Runs every test, and exits with 0 if they all pass
 * or 1 if any fails. The Makefile's check target builds and runs it.
 * @version 0.0.1
 * @date 2026-11-29
 * @copyright Copyright (c) 2026
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "sof_alloc.h"
#include "sof_diff.h"
#include "test.h"

/// @brief The longest sequences the dynamic-programming check handles.
#define LCS_MAX 400

/// @brief The ctx of the equal and traverse callbacks.
typedef struct strings_t {
    const char *a;
    const char *b;
    size_t compares;
    size_t visits;
    size_t stop_after;
} strings_t;

/// @brief The lengths of common subsequences, for lcs_length().
static uint16_t lcs_table[LCS_MAX + 1][LCS_MAX + 1];

/// @brief Compares characters of the strings in ctx, counting the calls.
static int chars_equal(size_t i, size_t j, void *ctx) {
    strings_t *s = ctx;
    s->compares++;
    return s->a[i] == s->b[j];
}

/// @brief Compares 2-byte elements.
static int shorts_equal(size_t i, size_t j, void *ctx) {
    const uint16_t *const *arrays = ctx;
    return arrays[0][i] == arrays[1][j];
}

/// @brief A malloc for an allocator that has no free, which
/// sof_diff_init() must refuse; never called.
static void *malloc_stub_unused(size_t size, void *ctx) {
    (void)size;
    (void)ctx;
    return NULL;
}

/// @brief Counts visits, and stops after stop_after if it isn't 0.
static int count_visit(const sof_diff_edit_t *edit, void *ctx) {
    strings_t *s = ctx;
    (void)edit;
    s->visits++;
    return s->stop_after != 0 && s->visits == s->stop_after ? 7 : 0;
}

/// @brief Returns the length of the longest common subsequence of a and b,
/// by dynamic programming, so a shortest script's length is
/// n + m - 2 * lcs.
static size_t lcs_length(const unsigned char *a, size_t n, const unsigned char *b, size_t m) {
    for (size_t i = 0; i <= n; i++) {
        for (size_t j = 0; j <= m; j++) {
            if (i == 0 || j == 0) {
                lcs_table[i][j] = 0;
            } else if (a[i - 1] == b[j - 1]) {
                lcs_table[i][j] = lcs_table[i - 1][j - 1] + 1;
            } else {
                lcs_table[i][j] = lcs_table[i - 1][j] > lcs_table[i][j - 1] ? lcs_table[i - 1][j] : lcs_table[i][j - 1];
            }
        }
    }
    return lcs_table[n][m];
}

/// @brief Returns 1 if d's edits are a correct script turning a (n bytes)
/// into b (m bytes): each starts where the last ended, equal runs are equal
/// and never next to each other, the ops between them are a delete, an insert
/// or a delete then an insert, and deleted and inserted add up.
static int script_valid(const sof_diff_t *d, const unsigned char *a, size_t n, const unsigned char *b, size_t m) {
    size_t i = 0, j = 0, deleted = 0, inserted = 0;
    if (d->a_count != n || d->b_count != m) {
        return 0;
    }
    for (size_t k = 0; k < d->count; k++) {
        const sof_diff_edit_t *e = &d->edits[k];
        if (e->a_index != i || e->b_index != j || e->count == 0) {
            return 0;
        }
        const sof_diff_edit_t *prev = k > 0 ? &d->edits[k - 1] : NULL;
        switch (e->op) {
        case SOF_DIFF_EQUAL:
            if (prev != NULL && prev->op == SOF_DIFF_EQUAL) {
                return 0;
            }
            if (i + e->count > n || j + e->count > m || memcmp(a + i, b + j, e->count) != 0) {
                return 0;
            }
            i += e->count;
            j += e->count;
            break;
        case SOF_DIFF_DELETE:
            if (prev != NULL && prev->op != SOF_DIFF_EQUAL) {
                return 0;
            }
            if (i + e->count > n) {
                return 0;
            }
            i += e->count;
            deleted += e->count;
            break;
        case SOF_DIFF_INSERT:
            if (prev != NULL && prev->op == SOF_DIFF_INSERT) {
                return 0;
            }
            if (j + e->count > m) {
                return 0;
            }
            j += e->count;
            inserted += e->count;
            break;
        default:
            return 0;
        }
    }
    return i == n && j == m && deleted == d->deleted && inserted == d->inserted;
}

/// @brief Compares two strings as arrays of characters.
static sof_diff_error_t diff_strings(sof_diff_t *d, const char *a, const char *b, size_t limit) {
    return sof_diff_compare_arrays(d, a, strlen(a), b, strlen(b), 1, limit);
}

/// @brief Checks that d is as it should be once freed or failed.
static void check_dead(sof_diff_t *d) {
    size_t position = 0;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_clear(d) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare(d, 1, 1, chars_equal, NULL, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(diff_strings(d, "a", "b", SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_next(d, &position) == NULL);
    CHECK(sof_diff_hunk_next(d, 3, &position, &hunk) == NULL);
    CHECK(sof_diff_traverse(d, count_visit, NULL) == -1);
    CHECK(sof_diff_free(d) == SOF_DIFF_ERROR);
}

static void test_init(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(d.ready == 1);
    CHECK(d.edits == NULL && d.count == 0 && d.capacity == 0);
    CHECK(sof_diff_free(&d) == SOF_DIFF_OK);
    CHECK(d.ready == 0);
}

static void test_bad_init(void) {
    sof_diff_t d;
    sof_alloc_t half = {malloc_stub_unused, NULL, NULL, NULL, NULL};
    CHECK(sof_diff_init(NULL, NULL) == SOF_DIFF_ERROR);
    CHECK(sof_diff_init(&d, &half) == SOF_DIFF_ERROR);
    CHECK(d.ready == 0);
    check_dead(&d);
}

/// @brief The example of Myers' paper: ABCABBA to CBABAC takes 5 edits.
static void test_myers_example(void) {
    sof_diff_t d;
    const char *a = "ABCABBA", *b = "CBABAC";
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, a, b, SOF_DIFF_MINIMAL) == SOF_DIFF_OK);
    CHECK(script_valid(&d, (const unsigned char *)a, 7, (const unsigned char *)b, 6));
    CHECK(d.deleted + d.inserted == 5);
    CHECK(d.deleted == 3 && d.inserted == 2);
    sof_diff_free(&d);
}

static void test_simple(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);

    // abcd to abxd: equal, delete, insert, equal.
    CHECK(diff_strings(&d, "abcd", "abxd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 4);
    CHECK(d.edits[0].op == SOF_DIFF_EQUAL && d.edits[0].a_index == 0 && d.edits[0].b_index == 0 && d.edits[0].count == 2);
    CHECK(d.edits[1].op == SOF_DIFF_DELETE && d.edits[1].a_index == 2 && d.edits[1].b_index == 2 && d.edits[1].count == 1);
    CHECK(d.edits[2].op == SOF_DIFF_INSERT && d.edits[2].a_index == 3 && d.edits[2].b_index == 2 && d.edits[2].count == 1);
    CHECK(d.edits[3].op == SOF_DIFF_EQUAL && d.edits[3].a_index == 3 && d.edits[3].b_index == 3 && d.edits[3].count == 1);

    // Insert only, at the start, middle and end.
    CHECK(diff_strings(&d, "bd", "abcde", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(script_valid(&d, (const unsigned char *)"bd", 2, (const unsigned char *)"abcde", 5));
    CHECK(d.deleted == 0 && d.inserted == 3 && d.count == 5);

    // Delete only.
    CHECK(diff_strings(&d, "abcde", "bd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.deleted == 3 && d.inserted == 0 && d.count == 5);
    CHECK(d.edits[0].op == SOF_DIFF_DELETE && d.edits[0].count == 1);

    // Nothing in common.
    CHECK(diff_strings(&d, "abc", "xyz", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 2);
    CHECK(d.edits[0].op == SOF_DIFF_DELETE && d.edits[0].count == 3);
    CHECK(d.edits[1].op == SOF_DIFF_INSERT && d.edits[1].a_index == 3 && d.edits[1].b_index == 0 && d.edits[1].count == 3);
    sof_diff_free(&d);
}

static void test_empty(void) {
    sof_diff_t d;
    size_t position = 0;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(sof_diff_compare_arrays(&d, NULL, 0, NULL, 0, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 0 && d.a_count == 0 && d.b_count == 0);
    CHECK(d.edits == NULL);
    CHECK(sof_diff_next(&d, &position) == NULL);
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == NULL);

    CHECK(sof_diff_compare_arrays(&d, NULL, 0, "abc", 3, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 1 && d.edits[0].op == SOF_DIFF_INSERT && d.edits[0].count == 3);
    CHECK(sof_diff_compare_arrays(&d, "abc", 3, NULL, 0, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 1 && d.edits[0].op == SOF_DIFF_DELETE && d.edits[0].count == 3);
    sof_diff_free(&d);
}

static void test_identical(void) {
    sof_diff_t d;
    strings_t s = {"the same text", "the same text", 0, 0, 0};
    size_t position = 0;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(sof_diff_compare(&d, 13, 13, chars_equal, &s, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 1 && d.edits[0].op == SOF_DIFF_EQUAL && d.edits[0].count == 13);
    CHECK(d.deleted == 0 && d.inserted == 0);
    // Matching the common start takes one compare per element.
    CHECK(s.compares == 13);
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == NULL);
    sof_diff_free(&d);
}

static void test_bad_arguments(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "ab", "ac", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count > 0);
    CHECK(sof_diff_compare(&d, 1, 1, NULL, NULL, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(d.count == 0 && d.a_count == 0);
    CHECK(diff_strings(&d, "ab", "ac", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(sof_diff_compare_arrays(&d, "ab", 2, "ac", 2, 0, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(d.count == 0);
    CHECK(sof_diff_compare_arrays(&d, NULL, 1, "a", 1, 1, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare_arrays(&d, "a", 1, NULL, 1, 1, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare(&d, PTRDIFF_MAX, PTRDIFF_MAX, chars_equal, NULL, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare(&d, SIZE_MAX, 0, chars_equal, NULL, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(d.count == 0);
    sof_diff_free(&d);
}

/// @brief Random strings from small alphabets, checked against the dynamic
/// programming answer: with SOF_DIFF_MINIMAL, and with SOF_DIFF_AUTO, whose
/// limit is too high to matter at these lengths, the script is a shortest
/// one; with small limits, it is correct and no shorter.
static void test_random_minimal(void) {
    static unsigned char a[LCS_MAX], b[LCS_MAX];
    uint64_t state = 0x5eed0d1ffULL;
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    for (int round = 0; round < 600; round++) {
        size_t n = next_random(&state) % (round < 300 ? 20 : LCS_MAX);
        size_t m = next_random(&state) % (round < 300 ? 20 : LCS_MAX);
        unsigned alphabet = 2 + (unsigned)(next_random(&state) % 6);
        for (size_t i = 0; i < n; i++) {
            a[i] = (unsigned char)('a' + next_random(&state) % alphabet);
        }
        // Make b from a by random edits, as text changes, half the time.
        if (round % 2 == 0) {
            size_t k = 0;
            for (size_t i = 0; i < n && k < m; i++) {
                uint64_t r = next_random(&state) % 10;
                if (r == 0) {
                    continue;
                }
                if (r == 1) {
                    b[k++] = (unsigned char)('a' + next_random(&state) % alphabet);
                    if (k == m) {
                        break;
                    }
                }
                b[k++] = a[i];
            }
            m = k;
        } else {
            for (size_t j = 0; j < m; j++) {
                b[j] = (unsigned char)('a' + next_random(&state) % alphabet);
            }
        }
        size_t shortest = n + m - 2 * lcs_length(a, n, b, m);
        CHECK(sof_diff_compare_arrays(&d, a, n, b, m, 1, SOF_DIFF_MINIMAL) == SOF_DIFF_OK);
        CHECK(script_valid(&d, a, n, b, m));
        CHECK(d.deleted + d.inserted == shortest);
        CHECK(sof_diff_compare_arrays(&d, a, n, b, m, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
        CHECK(script_valid(&d, a, n, b, m));
        CHECK(d.deleted + d.inserted == shortest);
        for (size_t limit = 1; limit <= 16; limit *= 4) {
            CHECK(sof_diff_compare_arrays(&d, a, n, b, m, 1, limit) == SOF_DIFF_OK);
            CHECK(script_valid(&d, a, n, b, m));
            CHECK(d.deleted + d.inserted >= shortest);
        }
    }
    sof_diff_free(&d);
}

/// @brief Long, very different sequences: with SOF_DIFF_AUTO the search
/// gives up early but the script is still correct, and close to the
/// shortest.
static void test_large(void) {
    enum { N = 4000 };
    static unsigned char a[N], b[N];
    uint64_t state = 0xb16b00b5ULL;
    sof_diff_t d;
    for (size_t i = 0; i < N; i++) {
        a[i] = (unsigned char)(next_random(&state) % 4);
        b[i] = (unsigned char)(next_random(&state) % 4);
    }
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(sof_diff_compare_arrays(&d, a, N, b, N, 1, SOF_DIFF_MINIMAL) == SOF_DIFF_OK);
    CHECK(script_valid(&d, a, N, b, N));
    size_t shortest = d.deleted + d.inserted;
    CHECK(sof_diff_compare_arrays(&d, a, N, b, N, 1, 64) == SOF_DIFF_OK);
    CHECK(script_valid(&d, a, N, b, N));
    CHECK(d.deleted + d.inserted >= shortest);
    CHECK(d.deleted + d.inserted < shortest + shortest / 2);
    // Completely different long sequences with limit = 1 split near one end
    // on every step; recursing on the smaller half keeps stack depth O(log N).
    enum { DEEP = 150000 };
    unsigned char *da = malloc(DEEP);
    unsigned char *db = malloc(DEEP);
    CHECK(da != NULL && db != NULL);
    memset(da, 'A', DEEP);
    memset(db, 'B', DEEP);
    CHECK(sof_diff_compare_arrays(&d, da, DEEP, db, DEEP, 1, 1) == SOF_DIFF_OK);
    CHECK(d.deleted == DEEP && d.inserted == DEEP && d.count == 2);
    CHECK(d.edits[0].op == SOF_DIFF_DELETE && d.edits[0].count == DEEP);
    CHECK(d.edits[1].op == SOF_DIFF_INSERT && d.edits[1].count == DEEP);
    free(da);
    free(db);
    sof_diff_free(&d);
}

static void test_element_sizes(void) {
    sof_diff_t d;
    uint64_t a8[] = {1, 2, 3, 4, 5}, b8[] = {1, 3, 4, 6, 5};
    uint32_t a4[] = {1, 2, 3, 4, 5}, b4[] = {1, 3, 4, 6, 5};
    uint16_t a2[] = {1, 2, 3, 4, 5}, b2[] = {1, 3, 4, 6, 5};
    const uint16_t *arrays[2] = {a2, b2};
    unsigned char a3[] = "aaabbbcccddd", b3[] = "aaacccxxxddd";
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(sof_diff_compare_arrays(&d, a8, 5, b8, 5, 8, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.deleted == 1 && d.inserted == 1 && d.count == 5);
    CHECK(d.edits[1].op == SOF_DIFF_DELETE && d.edits[1].a_index == 1);
    CHECK(d.edits[3].op == SOF_DIFF_INSERT && d.edits[3].b_index == 3);
    CHECK(sof_diff_compare_arrays(&d, a4, 5, b4, 5, 4, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.deleted == 1 && d.inserted == 1 && d.count == 5);
    CHECK(sof_diff_compare(&d, 5, 5, shorts_equal, arrays, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.deleted == 1 && d.inserted == 1 && d.count == 5);
    // Three-byte elements: aaa bbb ccc ddd to aaa ccc xxx ddd.
    CHECK(sof_diff_compare_arrays(&d, a3, 4, b3, 4, 3, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.deleted == 1 && d.inserted == 1);
    CHECK(d.edits[1].op == SOF_DIFF_DELETE && d.edits[1].a_index == 1 && d.edits[1].count == 1);
    sof_diff_free(&d);
}

static void test_next(void) {
    sof_diff_t d;
    size_t position = 0, visited = 0;
    const sof_diff_edit_t *e;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abcdefg", "abXdeYg", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    while ((e = sof_diff_next(&d, &position)) != NULL) {
        CHECK(e == &d.edits[visited]);
        visited++;
        CHECK(position == visited);
    }
    CHECK(visited == d.count);
    CHECK(sof_diff_next(&d, &position) == NULL);
    CHECK(sof_diff_next(&d, NULL) == NULL);
    sof_diff_free(&d);
}

static void test_traverse(void) {
    sof_diff_t d;
    strings_t s = {NULL, NULL, 0, 0, 0};
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abcdefg", "abXdeYg", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(sof_diff_traverse(&d, count_visit, &s) == 0);
    CHECK(s.visits == d.count);
    s.visits = 0;
    s.stop_after = 2;
    CHECK(sof_diff_traverse(&d, count_visit, &s) == 7);
    CHECK(s.visits == 2);
    CHECK(sof_diff_traverse(&d, NULL, &s) == 0);
    sof_diff_free(&d);
}

/// @brief Hunks for one change in the middle of 20 elements, and for
/// changes near each other and far apart.
static void test_hunks(void) {
    sof_diff_t d;
    size_t position;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);

    // One change: element 10 replaced.
    CHECK(diff_strings(&d, "abcdefghijKlmnopqrst", "abcdefghijXlmnopqrst", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == &hunk);
    CHECK(hunk.a_index == 7 && hunk.a_count == 7 && hunk.b_index == 7 && hunk.b_count == 7);
    CHECK(hunk.first == 0 && hunk.end == 4);
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == NULL);

    // No context: just the change.
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 0, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 10 && hunk.a_count == 1 && hunk.b_index == 10 && hunk.b_count == 1);
    CHECK(hunk.first == 1 && hunk.end == 3);

    // Context reaching past both ends.
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 100, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 0 && hunk.a_count == 20 && hunk.b_index == 0 && hunk.b_count == 20);
    CHECK(hunk.first == 0 && hunk.end == 4);

    // Changes at 2 and 9, 6 equal between: one hunk with context 3, two
    // with context 2.
    CHECK(diff_strings(&d, "abCdefghiJklmnopqrst", "abdefghiklmnopqrst", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 5);
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 0 && hunk.a_count == 13 && hunk.b_index == 0 && hunk.b_count == 11);
    CHECK(hunk.first == 0 && hunk.end == 5);
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == NULL);
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 2, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 0 && hunk.a_count == 5 && hunk.b_index == 0 && hunk.b_count == 4);
    CHECK(hunk.first == 0 && hunk.end == 3);
    CHECK(sof_diff_hunk_next(&d, 2, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 7 && hunk.a_count == 5 && hunk.b_index == 6 && hunk.b_count == 4);
    CHECK(hunk.first == 2 && hunk.end == 5);
    CHECK(sof_diff_hunk_next(&d, 2, &position, &hunk) == NULL);

    // A change at the very end, and an insert into an empty sequence.
    CHECK(diff_strings(&d, "abcdef", "abcdefgh", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 3 && hunk.a_count == 3 && hunk.b_index == 3 && hunk.b_count == 5);
    CHECK(hunk.first == 0 && hunk.end == 2);
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) == NULL);
    CHECK(sof_diff_compare_arrays(&d, NULL, 0, "xy", 2, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
    position = 0;
    CHECK(sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL);
    CHECK(hunk.a_index == 0 && hunk.a_count == 0 && hunk.b_index == 0 && hunk.b_count == 2);
    CHECK(hunk.first == 0 && hunk.end == 1);

    position = 0;
    CHECK(sof_diff_hunk_next(&d, 3, NULL, &hunk) == NULL);
    CHECK(sof_diff_hunk_next(&d, 3, &position, NULL) == NULL);
    sof_diff_free(&d);
}

/// @brief Every hunk of random diffs covers its edits, the hunks don't
/// overlap, and between them they hold every change.
static void test_hunks_random(void) {
    static unsigned char a[300], b[300];
    uint64_t state = 0x4c4c4cULL;
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    for (int round = 0; round < 200; round++) {
        size_t n = next_random(&state) % 300, m = 0;
        for (size_t i = 0; i < n; i++) {
            a[i] = (unsigned char)(next_random(&state) % 26);
            uint64_t r = next_random(&state) % 20;
            if (r == 0) {
                b[m++] = 100;
            }
            if (r != 1) {
                b[m++] = a[i];
            }
        }
        size_t context = next_random(&state) % 5;
        CHECK(sof_diff_compare_arrays(&d, a, n, b, m, 1, SOF_DIFF_AUTO) == SOF_DIFF_OK);
        size_t position = 0, a_end = 0, b_end = 0, changes = 0, last_end = 0;
        sof_diff_hunk_t hunk;
        while (sof_diff_hunk_next(&d, context, &position, &hunk) != NULL) {
            CHECK(hunk.a_index >= a_end && hunk.b_index >= b_end);
            CHECK(hunk.first >= (last_end > 0 ? last_end - 1 : 0) && hunk.first < hunk.end && hunk.end <= d.count);
            for (size_t k = hunk.first; k < hunk.end; k++) {
                const sof_diff_edit_t *e = &d.edits[k];
                if (e->op != SOF_DIFF_EQUAL) {
                    changes += e->count;
                    CHECK(e->a_index >= hunk.a_index && e->b_index >= hunk.b_index);
                    CHECK(e->a_index + (e->op == SOF_DIFF_DELETE ? e->count : 0) <= hunk.a_index + hunk.a_count);
                    CHECK(e->b_index + (e->op == SOF_DIFF_INSERT ? e->count : 0) <= hunk.b_index + hunk.b_count);
                }
            }
            a_end = hunk.a_index + hunk.a_count;
            b_end = hunk.b_index + hunk.b_count;
            last_end = hunk.end;
        }
        CHECK(changes == d.deleted + d.inserted);
        CHECK(a_end <= n && b_end <= m);
    }
    sof_diff_free(&d);
}

static void test_clear(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abc", "abd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    size_t capacity = d.capacity;
    CHECK(sof_diff_clear(&d) == SOF_DIFF_OK);
    CHECK(d.count == 0 && d.a_count == 0 && d.b_count == 0 && d.deleted == 0 && d.inserted == 0);
    CHECK(d.capacity == capacity && d.edits != NULL);
    CHECK(diff_strings(&d, "abc", "abd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(d.count == 3);
    sof_diff_free(&d);
}

static void test_null(void) {
    size_t position = 0;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_clear(NULL) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare(NULL, 1, 1, chars_equal, NULL, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_compare_arrays(NULL, "a", 1, "b", 1, 1, SOF_DIFF_AUTO) == SOF_DIFF_ERROR);
    CHECK(sof_diff_free(NULL) == SOF_DIFF_ERROR);
    CHECK(sof_diff_hunk_next(NULL, 3, &position, &hunk) == NULL);
    CHECK(sof_diff_next(NULL, &position) == NULL);
    CHECK(sof_diff_traverse(NULL, count_visit, NULL) == -1);
}

static void test_freed(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abc", "abd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    CHECK(sof_diff_free(&d) == SOF_DIFF_OK);
    check_dead(&d);
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abc", "abd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    sof_diff_free(&d);
}

/// @brief Fails each allocation of several comparisons in turn: each
/// failure returns SOF_DIFF_NO_MEM with the diff empty and usable, nothing
/// leaks, and every free has the right size.
static void test_no_memory(void) {
    static const char *pairs[][2] = {
        {"abcdefghij", "abXdefYhij"},
        {"same", "same"},
        {"", "abc"},
        {"abc", ""},
        {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "abababababababababababababababababababab"},
    };
    for (size_t p = 0; p < sizeof(pairs) / sizeof(pairs[0]); p++) {
        int succeeded = 0;
        for (size_t fail_at = 1; !succeeded; fail_at++) {
            test_alloc_t state = {0};
            state.fail_at = fail_at;
            sof_alloc_t alloc = test_allocator(&state);
            sof_diff_t d;
            CHECK(sof_diff_init(&d, &alloc) == SOF_DIFF_OK);
            sof_diff_error_t rc = diff_strings(&d, pairs[p][0], pairs[p][1], SOF_DIFF_AUTO);
            if (rc == SOF_DIFF_OK) {
                succeeded = 1;
                CHECK(script_valid(&d, (const unsigned char *)pairs[p][0], strlen(pairs[p][0]), (const unsigned char *)pairs[p][1], strlen(pairs[p][1])));
            } else {
                CHECK(rc == SOF_DIFF_NO_MEM);
                CHECK(d.count == 0 && d.a_count == 0 && d.ready);
                // Still usable once memory is there again.
                state.fail_at = 0;
                CHECK(diff_strings(&d, "ab", "ac", SOF_DIFF_AUTO) == SOF_DIFF_OK);
                CHECK(d.count == 3);
            }
            CHECK(sof_diff_free(&d) == SOF_DIFF_OK);
            CHECK(state.live == 0);
            CHECK(state.bad == 0);
            CHECK(fail_at < 100);
        }
    }
}

static void test_const_diff(void) {
    sof_diff_t d;
    CHECK(sof_diff_init(&d, NULL) == SOF_DIFF_OK);
    CHECK(diff_strings(&d, "abc", "abd", SOF_DIFF_AUTO) == SOF_DIFF_OK);
    const sof_diff_t *c = &d;
    size_t position = 0;
    sof_diff_hunk_t hunk;
    CHECK(sof_diff_next(c, &position) != NULL);
    position = 0;
    CHECK(sof_diff_hunk_next(c, 1, &position, &hunk) != NULL);
    CHECK(sof_diff_traverse(c, NULL, NULL) == 0);
    sof_diff_free(&d);
}

int main(void) {
    printf("sof_diff:\n");
    run("init and free", test_init);
    run("init with bad arguments", test_bad_init);
    run("Myers' example", test_myers_example);
    run("simple edits", test_simple);
    run("empty sequences", test_empty);
    run("identical sequences", test_identical);
    run("bad arguments", test_bad_arguments);
    run("shortest scripts against dynamic programming", test_random_minimal);
    run("long, very different sequences", test_large);
    run("element sizes and the callback", test_element_sizes);
    run("next", test_next);
    run("traverse and early stop", test_traverse);
    run("hunks", test_hunks);
    run("hunks of random diffs", test_hunks_random);
    run("clear", test_clear);
    run("NULL diff", test_null);
    run("freed diff", test_freed);
    run("allocation failures", test_no_memory);
    run("const diff", test_const_diff);
    return test_report();
}
