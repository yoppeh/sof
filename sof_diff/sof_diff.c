/**
 * @file sof_diff.c
 * @author Warren Mann (warren@nonvol.io)
 * @brief The differences between two sequences, as an edit script, in c.
 * @details Myers' O(ND) algorithm in linear space, as in "An O(ND)
 * Difference Algorithm and Its Variations" (1986), in the form GNU diff
 * uses: each problem is split at the middle of a shortest edit path, found
 * by searching forward from its start and backward from its end at once,
 * and the two halves are solved in turn. When a split's search goes on for
 * more than the limit, it settles for the furthest point either search has
 * reached. The elements found changed are marked in two arrays of flags,
 * from which the edits are built at the end.
 * @version 0.0.1
 * @date 2026-11-29
 * @copyright Copyright (c) 2026
 */

#include <stdint.h>
#include <string.h>

#include "sof_diff.h"

/// @brief The capacity of the edit array when it is first allocated.
#define SOF_DIFF_FIRST_CAPACITY 16

/// @brief The smallest limit SOF_DIFF_AUTO chooses.
#define SOF_DIFF_AUTO_MIN 4096

/// @brief The arrays sof_diff_compare_arrays() compares, as the ctx of its
/// equal functions.
typedef struct arrays_t {
    const unsigned char *a;
    const unsigned char *b;
    size_t size;
} arrays_t;

/// @brief The state of one comparison.
typedef struct work_t {
    /// @brief The application's equal function and its ctx.
    sof_diff_equal_func_t eq;
    void *ctx;
    /// @brief The furthest x reached on each diagonal by the forward and
    /// backward searches, indexed by diagonal (x - y) plus doff.
    ptrdiff_t *fd;
    ptrdiff_t *bd;
    ptrdiff_t doff;
    /// @brief A flag for each element of each sequence from base on, set if
    /// it is deleted or inserted.
    unsigned char *a_changed;
    unsigned char *b_changed;
    ptrdiff_t base;
    /// @brief The number of edit steps a split searches before settling.
    size_t limit;
} work_t;

/// @brief Where a problem is split: its two halves are (xoff, xmid) by
/// (yoff, ymid) and (xmid, xlim) by (ymid, ylim).
typedef struct partition_t {
    ptrdiff_t xmid;
    ptrdiff_t ymid;
} partition_t;

static int arrays_equal(size_t i, size_t j, void *ctx);
static int arrays_equal_1(size_t i, size_t j, void *ctx);
static int arrays_equal_4(size_t i, size_t j, void *ctx);
static int arrays_equal_8(size_t i, size_t j, void *ctx);
static size_t auto_limit(size_t n);
static sof_diff_error_t build(sof_diff_t *d, const work_t *w, size_t n, size_t m);
static void compare_seq(work_t *w, ptrdiff_t xoff, ptrdiff_t xlim, ptrdiff_t yoff, ptrdiff_t ylim);
static sof_diff_error_t push(sof_diff_t *d, sof_diff_op_t op, size_t a_index, size_t b_index, size_t count);
static void reset(sof_diff_t *d);
static sof_diff_error_t run(sof_diff_t *d, size_t a_count, size_t b_count, sof_diff_equal_func_t eq, void *ctx, size_t limit);
static void split(work_t *w, ptrdiff_t xoff, ptrdiff_t xlim, ptrdiff_t yoff, ptrdiff_t ylim, partition_t *part);

sof_diff_error_t sof_diff_clear(sof_diff_t *d) {
    if (d == NULL || !d->ready) {
        return SOF_DIFF_ERROR;
    }
    reset(d);
    return SOF_DIFF_OK;
}

sof_diff_error_t sof_diff_compare(sof_diff_t *d, size_t a_count, size_t b_count, sof_diff_equal_func_t eq_func, void *ctx, size_t limit) {
    if (d == NULL || !d->ready) {
        return SOF_DIFF_ERROR;
    }
    if (eq_func == NULL) {
        reset(d);
        return SOF_DIFF_ERROR;
    }
    return run(d, a_count, b_count, eq_func, ctx, limit);
}

sof_diff_error_t sof_diff_compare_arrays(sof_diff_t *d, const void *a, size_t a_count, const void *b, size_t b_count, size_t element_size, size_t limit) {
    if (d == NULL || !d->ready) {
        return SOF_DIFF_ERROR;
    }
    if (element_size == 0 || (a == NULL && a_count > 0) || (b == NULL && b_count > 0)) {
        reset(d);
        return SOF_DIFF_ERROR;
    }
    arrays_t arrays = {a, b, element_size};
    sof_diff_equal_func_t eq = arrays_equal;
    if (element_size == 1) {
        eq = arrays_equal_1;
    } else if (element_size == 4) {
        eq = arrays_equal_4;
    } else if (element_size == 8) {
        eq = arrays_equal_8;
    }
    return run(d, a_count, b_count, eq, &arrays, limit);
}

sof_diff_error_t sof_diff_free(sof_diff_t *d) {
    if (d == NULL || !d->ready) {
        return SOF_DIFF_ERROR;
    }
    if (d->edits != NULL) {
        sof_alloc_free(&d->alloc, d->edits, d->capacity * sizeof(sof_diff_edit_t));
    }
    memset(d, 0, sizeof(*d));
    return SOF_DIFF_OK;
}

sof_diff_hunk_t *sof_diff_hunk_next(const sof_diff_t *d, size_t context, size_t *position, sof_diff_hunk_t *hunk) {
    if (d == NULL || !d->ready || position == NULL || hunk == NULL) {
        return NULL;
    }
    const sof_diff_edit_t *edits = d->edits;
    size_t i = *position;
    while (i < d->count && edits[i].op == SOF_DIFF_EQUAL) {
        i++;
    }
    if (i >= d->count) {
        return NULL;
    }
    // The context before the first change comes from the end of the equal
    // run before it, if there is one.
    size_t first = i;
    size_t before = 0;
    if (i > 0) {
        before = edits[i - 1].count < context ? edits[i - 1].count : context;
        if (before > 0) {
            first = i - 1;
        }
    }
    // Take in changes until an equal run too long to join them, or the end.
    size_t j = i;
    size_t after = 0;
    for (;;) {
        while (j < d->count && edits[j].op != SOF_DIFF_EQUAL) {
            j++;
        }
        if (j == d->count) {
            break;
        }
        size_t run_count = edits[j].count;
        if (j + 1 < d->count && (run_count <= context || run_count - context <= context)) {
            j++;
            continue;
        }
        after = run_count < context ? run_count : context;
        break;
    }
    size_t a_end = (j < d->count ? edits[j].a_index : d->a_count) + after;
    size_t b_end = (j < d->count ? edits[j].b_index : d->b_count) + after;
    hunk->a_index = edits[i].a_index - before;
    hunk->b_index = edits[i].b_index - before;
    hunk->a_count = a_end - hunk->a_index;
    hunk->b_count = b_end - hunk->b_index;
    hunk->first = first;
    hunk->end = after > 0 ? j + 1 : j;
    *position = j;
    return hunk;
}

sof_diff_error_t sof_diff_init(sof_diff_t *d, const sof_alloc_t *alloc) {
    if (d == NULL) {
        return SOF_DIFF_ERROR;
    }
    memset(d, 0, sizeof(*d));
    if (!sof_alloc_valid(alloc)) {
        return SOF_DIFF_ERROR;
    }
    if (alloc != NULL) {
        d->alloc = *alloc;
    }
    d->ready = 1;
    return SOF_DIFF_OK;
}

const sof_diff_edit_t *sof_diff_next(const sof_diff_t *d, size_t *position) {
    if (d == NULL || !d->ready || position == NULL || *position >= d->count) {
        return NULL;
    }
    return &d->edits[(*position)++];
}

int sof_diff_traverse(const sof_diff_t *d, sof_diff_traverse_func_t cb, void *ctx) {
    if (d == NULL || !d->ready) {
        return -1;
    }
    if (cb == NULL) {
        return 0;
    }
    for (size_t i = 0; i < d->count; i++) {
        int rc = cb(&d->edits[i], ctx);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
}

/// @brief Compares elements of any size with memcmp().
static int arrays_equal(size_t i, size_t j, void *ctx) {
    const arrays_t *arrays = ctx;
    return memcmp(arrays->a + i * arrays->size, arrays->b + j * arrays->size, arrays->size) == 0;
}

/// @brief Compares bytes.
static int arrays_equal_1(size_t i, size_t j, void *ctx) {
    const arrays_t *arrays = ctx;
    return arrays->a[i] == arrays->b[j];
}

/// @brief Compares 4-byte elements, which needn't be aligned.
static int arrays_equal_4(size_t i, size_t j, void *ctx) {
    const arrays_t *arrays = ctx;
    uint32_t x, y;
    memcpy(&x, arrays->a + i * 4, 4);
    memcpy(&y, arrays->b + j * 4, 4);
    return x == y;
}

/// @brief Compares 8-byte elements, which needn't be aligned.
static int arrays_equal_8(size_t i, size_t j, void *ctx) {
    const arrays_t *arrays = ctx;
    uint64_t x, y;
    memcpy(&x, arrays->a + i * 8, 8);
    memcpy(&y, arrays->b + j * 8, 8);
    return x == y;
}

/// @brief Returns the limit SOF_DIFF_AUTO stands for with n diagonals: about
/// their square root, as GNU diff chooses it, but at least
/// SOF_DIFF_AUTO_MIN.
static size_t auto_limit(size_t n) {
    size_t limit = 1;
    for (; n != 0; n >>= 2) {
        limit <<= 1;
    }
    return limit < SOF_DIFF_AUTO_MIN ? SOF_DIFF_AUTO_MIN : limit;
}

/// @brief Builds the edits from the changed flags of the n elements of the
/// first sequence and the m of the second from w->base on; those outside
/// are equal.
static sof_diff_error_t build(sof_diff_t *d, const work_t *w, size_t n, size_t m) {
    size_t base = (size_t)w->base;
    size_t i = 0, j = 0;
    while (i < d->a_count || j < d->b_count) {
        size_t before_i = i, before_j = j;
        size_t k = 0;
        while (i + k < d->a_count && j + k < d->b_count && !(i + k >= base && i + k - base < n && w->a_changed[i + k - base]) && !(j + k >= base && j + k - base < m && w->b_changed[j + k - base])) {
            k++;
        }
        if (k > 0 && push(d, SOF_DIFF_EQUAL, i, j, k) != SOF_DIFF_OK) {
            return SOF_DIFF_NO_MEM;
        }
        i += k;
        j += k;
        for (k = 0; i + k < d->a_count && i + k >= base && i + k - base < n && w->a_changed[i + k - base]; k++) {
        }
        if (k > 0 && push(d, SOF_DIFF_DELETE, i, j, k) != SOF_DIFF_OK) {
            return SOF_DIFF_NO_MEM;
        }
        i += k;
        d->deleted += k;
        for (k = 0; j + k < d->b_count && j + k >= base && j + k - base < m && w->b_changed[j + k - base]; k++) {
        }
        if (k > 0 && push(d, SOF_DIFF_INSERT, i, j, k) != SOF_DIFF_OK) {
            return SOF_DIFF_NO_MEM;
        }
        j += k;
        d->inserted += k;
        if (i == before_i && j == before_j) {
            break;
        }
    }
    return SOF_DIFF_OK;
}

/// @brief Finds the changes between elements xoff to xlim of the first
/// sequence and yoff to ylim of the second, marking them in w's flags. The
/// smaller half of each split is solved by recursion and the larger in the
/// loop, keeping the call depth logarithmic even on skewed splits.
static void compare_seq(work_t *w, ptrdiff_t xoff, ptrdiff_t xlim, ptrdiff_t yoff, ptrdiff_t ylim) {
    for (;;) {
        while (xoff < xlim && yoff < ylim && w->eq((size_t)xoff, (size_t)yoff, w->ctx)) {
            xoff++;
            yoff++;
        }
        while (xoff < xlim && yoff < ylim && w->eq((size_t)(xlim - 1), (size_t)(ylim - 1), w->ctx)) {
            xlim--;
            ylim--;
        }
        if (xoff == xlim) {
            if (ylim > yoff) {
                memset(w->b_changed + (yoff - w->base), 1, (size_t)(ylim - yoff));
            }
            return;
        }
        if (yoff == ylim) {
            if (xlim > xoff) {
                memset(w->a_changed + (xoff - w->base), 1, (size_t)(xlim - xoff));
            }
            return;
        }
        partition_t part;
        split(w, xoff, xlim, yoff, ylim, &part);
        ptrdiff_t first = (part.xmid - xoff) + (part.ymid - yoff);
        ptrdiff_t second = (xlim - part.xmid) + (ylim - part.ymid);
        if (first <= second) {
            compare_seq(w, xoff, part.xmid, yoff, part.ymid);
            xoff = part.xmid;
            yoff = part.ymid;
        } else {
            compare_seq(w, part.xmid, xlim, part.ymid, ylim);
            xlim = part.xmid;
            ylim = part.ymid;
        }
    }
}

/// @brief Appends an edit, growing the array if it is full.
static sof_diff_error_t push(sof_diff_t *d, sof_diff_op_t op, size_t a_index, size_t b_index, size_t count) {
    if (d->count == d->capacity) {
        sof_diff_edit_t *edits;
        size_t capacity;
        if (d->edits == NULL) {
            capacity = SOF_DIFF_FIRST_CAPACITY;
            edits = sof_alloc_malloc(&d->alloc, capacity * sizeof(sof_diff_edit_t));
        } else {
            if (d->capacity > SIZE_MAX / 2 / sizeof(sof_diff_edit_t)) {
                return SOF_DIFF_NO_MEM;
            }
            capacity = d->capacity * 2;
            edits = sof_alloc_realloc(&d->alloc, d->edits, d->capacity * sizeof(sof_diff_edit_t), capacity * sizeof(sof_diff_edit_t));
        }
        if (edits == NULL) {
            return SOF_DIFF_NO_MEM;
        }
        d->edits = edits;
        d->capacity = capacity;
    }
    sof_diff_edit_t *e = &d->edits[d->count++];
    e->op = op;
    e->a_index = a_index;
    e->b_index = b_index;
    e->count = count;
    return SOF_DIFF_OK;
}

/// @brief Forgets the edits, keeping the array.
static void reset(sof_diff_t *d) {
    d->count = 0;
    d->a_count = 0;
    d->b_count = 0;
    d->deleted = 0;
    d->inserted = 0;
}

/// @brief Compares two sequences through eq, for sof_diff_compare() and
/// sof_diff_compare_arrays(), once their arguments are checked.
static sof_diff_error_t run(sof_diff_t *d, size_t a_count, size_t b_count, sof_diff_equal_func_t eq, void *ctx, size_t limit) {
    reset(d);
    if (a_count > PTRDIFF_MAX / 2 || b_count > PTRDIFF_MAX / 2 - a_count) {
        return SOF_DIFF_ERROR;
    }
    d->a_count = a_count;
    d->b_count = b_count;

    // The elements the sequences start and end with in common need no work
    // space, so identical sequences need none at all.
    size_t prefix = 0;
    while (prefix < a_count && prefix < b_count && eq(prefix, prefix, ctx)) {
        prefix++;
    }
    size_t suffix = 0;
    while (suffix < a_count - prefix && suffix < b_count - prefix && eq(a_count - 1 - suffix, b_count - 1 - suffix, ctx)) {
        suffix++;
    }
    size_t n = a_count - prefix - suffix;
    size_t m = b_count - prefix - suffix;

    work_t w = {eq, ctx, NULL, NULL, 0, NULL, NULL, (ptrdiff_t)prefix, 0};
    unsigned char *flags = NULL;
    ptrdiff_t *diagonals = NULL;
    size_t diagonal_count = n + m + 3;
    sof_diff_error_t rc = SOF_DIFF_OK;
    if (n + m > 0) {
        flags = sof_alloc_calloc(&d->alloc, n + m, 1);
        if (flags == NULL) {
            rc = SOF_DIFF_NO_MEM;
            goto done;
        }
        w.a_changed = flags;
        w.b_changed = flags + n;
    }
    if (n > 0 && m > 0) {
        if (diagonal_count > SIZE_MAX / 2 / sizeof(ptrdiff_t)) {
            rc = SOF_DIFF_NO_MEM;
            goto done;
        }
        diagonals = sof_alloc_malloc(&d->alloc, 2 * diagonal_count * sizeof(ptrdiff_t));
        if (diagonals == NULL) {
            rc = SOF_DIFF_NO_MEM;
            goto done;
        }
        // Diagonals run from -m to n relative to the region's corner, and
        // the searches look one beyond each end.
        w.fd = diagonals;
        w.bd = diagonals + diagonal_count;
        w.doff = (ptrdiff_t)m + 1;
        w.limit = limit == SOF_DIFF_AUTO ? auto_limit(diagonal_count) : limit;
    }
    if (n + m > 0) {
        compare_seq(&w, (ptrdiff_t)prefix, (ptrdiff_t)(prefix + n), (ptrdiff_t)prefix, (ptrdiff_t)(prefix + m));
    }
    rc = build(d, &w, n, m);

done:
    if (diagonals != NULL) {
        sof_alloc_free(&d->alloc, diagonals, 2 * diagonal_count * sizeof(ptrdiff_t));
    }
    if (flags != NULL) {
        sof_alloc_free(&d->alloc, flags, n + m);
    }
    if (rc != SOF_DIFF_OK) {
        reset(d);
    }
    return rc;
}

/// @brief Finds where to split the problem of elements xoff to xlim of the
/// first sequence and yoff to ylim of the second, whose first and last
/// elements differ: the middle of a shortest edit path, or once the search
/// has taken w->limit steps, the furthest point it has reached.
/// @details The forward search finds, for each edit cost c and each
/// diagonal, the furthest x reachable from the top left with c edits, and
/// the backward search the same from the bottom right. When the two meet on
/// a diagonal, the point where they meet is on a shortest path. Diagonals
/// are numbered x - y in the sequences' own coordinates, so they run from
/// xoff - ylim to xlim - yoff, and fd and bd are indexed by them plus doff.
static void split(work_t *w, ptrdiff_t xoff, ptrdiff_t xlim, ptrdiff_t yoff, ptrdiff_t ylim, partition_t *part) {
    ptrdiff_t *fd = w->fd + w->doff;
    ptrdiff_t *bd = w->bd + w->doff;
    ptrdiff_t dmin = xoff - ylim;
    ptrdiff_t dmax = xlim - yoff;
    ptrdiff_t fmid = xoff - yoff;
    ptrdiff_t bmid = xlim - ylim;
    ptrdiff_t fmin = fmid, fmax = fmid;
    ptrdiff_t bmin = bmid, bmax = bmid;
    int odd = (fmid - bmid) & 1;
    fd[fmid] = xoff;
    bd[bmid] = xlim;
    for (size_t c = 1;; c++) {
        // Extend the forward search by one edit on each diagonal it can
        // reach, keeping a sentinel just beyond each end of its range.
        if (fmin > dmin) {
            fd[--fmin - 1] = -1;
        } else {
            fmin++;
        }
        if (fmax < dmax) {
            fd[++fmax + 1] = -1;
        } else {
            fmax--;
        }
        for (ptrdiff_t k = fmax; k >= fmin; k -= 2) {
            ptrdiff_t tlo = fd[k - 1], thi = fd[k + 1];
            ptrdiff_t x = tlo < thi ? thi : tlo + 1;
            ptrdiff_t y = x - k;
            while (x < xlim && y < ylim && w->eq((size_t)x, (size_t)y, w->ctx)) {
                x++;
                y++;
            }
            fd[k] = x;
            if (odd && bmin <= k && k <= bmax && bd[k] <= x) {
                part->xmid = x;
                part->ymid = y;
                return;
            }
        }
        // Likewise the backward search.
        if (bmin > dmin) {
            bd[--bmin - 1] = PTRDIFF_MAX;
        } else {
            bmin++;
        }
        if (bmax < dmax) {
            bd[++bmax + 1] = PTRDIFF_MAX;
        } else {
            bmax--;
        }
        for (ptrdiff_t k = bmax; k >= bmin; k -= 2) {
            ptrdiff_t tlo = bd[k - 1], thi = bd[k + 1];
            ptrdiff_t x = tlo < thi ? tlo : thi - 1;
            ptrdiff_t y = x - k;
            while (xoff < x && yoff < y && w->eq((size_t)(x - 1), (size_t)(y - 1), w->ctx)) {
                x--;
                y--;
            }
            bd[k] = x;
            if (!odd && fmin <= k && k <= fmax && x <= fd[k]) {
                part->xmid = x;
                part->ymid = y;
                return;
            }
        }
        if (c < w->limit) {
            continue;
        }
        // Too expensive: split at whichever search has come furthest, the
        // forward one's point with the greatest x + y or the backward one's
        // with the least.
        ptrdiff_t fxybest = -1, fxbest = xoff;
        for (ptrdiff_t k = fmax; k >= fmin; k -= 2) {
            ptrdiff_t x = fd[k] < xlim ? fd[k] : xlim;
            ptrdiff_t y = x - k;
            if (ylim < y) {
                x = ylim + k;
                y = ylim;
            }
            if (fxybest < x + y) {
                fxybest = x + y;
                fxbest = x;
            }
        }
        ptrdiff_t bxybest = PTRDIFF_MAX, bxbest = xlim;
        for (ptrdiff_t k = bmax; k >= bmin; k -= 2) {
            ptrdiff_t x = bd[k] > xoff ? bd[k] : xoff;
            ptrdiff_t y = x - k;
            if (y < yoff) {
                x = yoff + k;
                y = yoff;
            }
            if (x + y < bxybest) {
                bxybest = x + y;
                bxbest = x;
            }
        }
        if ((xlim + ylim) - bxybest < fxybest - (xoff + yoff)) {
            part->xmid = fxbest;
            part->ymid = fxybest - fxbest;
        } else {
            part->xmid = bxbest;
            part->ymid = bxybest - bxbest;
        }
        return;
    }
}
