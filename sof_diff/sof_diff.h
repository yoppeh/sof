/**
 * @file sof_diff.h
 * @author Warren Mann (warren@nonvol.io)
 * @brief The differences between two sequences, as an edit script, in c.
 * @details sof_diff_compare() compares two sequences of any kind, through a
 * callback that says whether an element of the first equals one of the
 * second, and sof_diff_compare_arrays() compares two arrays of fixed-size
 * elements byte by byte. Either finds a shortest edit script with Myers'
 * O(ND) algorithm, in linear space, giving up on the shortest for a short
 * one when the sequences are very different, as GNU diff does, unless asked
 * not to. The script is a list of edits, runs of elements that are equal,
 * deleted from the first sequence or inserted from the second, and
 * sof_diff_hunk_next() groups the changes with lines of context around
 * them, as a unified diff shows them.
 * @version 0.0.1
 * @date 2026-11-29
 * @copyright Copyright (c) 2026
 */

#ifndef SOF_DIFF_H
#define SOF_DIFF_H

#include <stddef.h>
#include <stdint.h>

#include "sof_alloc.h"

/// @brief The limit for sof_diff_compare() and sof_diff_compare_arrays()
/// that has them choose one from the lengths of the sequences, as GNU diff
/// does: at least 4096 edits.
#define SOF_DIFF_AUTO ((size_t)0)

/// @brief The limit for sof_diff_compare() and sof_diff_compare_arrays()
/// that has them always find a shortest edit script, however long that
/// takes.
#define SOF_DIFF_MINIMAL SIZE_MAX

/**
 * @brief Error codes for the diff functions.
 */
typedef enum sof_diff_error_t {
    SOF_DIFF_OK = 0,
    SOF_DIFF_NO_MEM,
    SOF_DIFF_NO_MATCH,
    SOF_DIFF_ERROR,
} sof_diff_error_t;

/**
 * @brief What an edit does.
 */
typedef enum sof_diff_op_t {
    /// @brief Elements that are the same in both sequences.
    SOF_DIFF_EQUAL = 0,
    /// @brief Elements of the first sequence that aren't in the second.
    SOF_DIFF_DELETE,
    /// @brief Elements of the second sequence that aren't in the first.
    SOF_DIFF_INSERT,
} sof_diff_op_t;

/**
 * @brief One edit of the script: a run of elements equal, deleted or
 * inserted.
 * @details a_index and b_index are where the run starts in each sequence,
 * counting from 0. An equal run covers count elements of both from there, a
 * delete count elements of the first, starting at a_index, and an insert
 * count elements of the second, starting at b_index. For a delete, b_index
 * is where the second sequence is at that point, and for an insert,
 * a_index, so every edit starts where the one before it ended.
 */
typedef struct sof_diff_edit_t {
    /// @brief What the edit does.
    sof_diff_op_t op;
    /// @brief Where the edit starts in the first sequence.
    size_t a_index;
    /// @brief Where the edit starts in the second sequence.
    size_t b_index;
    /// @brief The number of elements in the run, at least 1.
    size_t count;
} sof_diff_edit_t;

/**
 * @brief A group of changes with the equal elements around them, from
 * sof_diff_hunk_next().
 * @details The hunk covers a_count elements of the first sequence from
 * a_index and b_count of the second from b_index, as a unified diff's
 * "@@ -a,b +c,d @@" line describes. Its edits are those from first up to,
 * but not including, end. The first and last of them may be equal runs that
 * reach beyond the hunk, of which only the context inside it belongs to the
 * hunk; every other edit belongs to it whole.
 */
typedef struct sof_diff_hunk_t {
    /// @brief Where the hunk starts in the first sequence.
    size_t a_index;
    /// @brief The number of elements of the first sequence in the hunk.
    size_t a_count;
    /// @brief Where the hunk starts in the second sequence.
    size_t b_index;
    /// @brief The number of elements of the second sequence in the hunk.
    size_t b_count;
    /// @brief The index of the hunk's first edit.
    size_t first;
    /// @brief The index after the hunk's last edit.
    size_t end;
} sof_diff_hunk_t;

/**
 * @brief Says whether element a_index of the first sequence equals element
 * b_index of the second.
 * @details Called by sof_diff_compare() many times, for elements in any
 * order, so it should be fast: comparing hashes, or interned strings by
 * pointer, rather than whole lines. It must say the same of the same two
 * elements every time, and must not call into the diff. ctx is the ctx given
 * to sof_diff_compare().
 * @return Non-zero if the elements are equal, or 0 if they differ.
 */
typedef int (*sof_diff_equal_func_t)(size_t a_index, size_t b_index, void *ctx);

/**
 * @brief Called for each edit visited by sof_diff_traverse().
 * @details Return 0 to continue, or a non-zero value to stop the traversal
 * early. It must not call a function that changes the diff. ctx is the ctx
 * given to sof_diff_traverse().
 */
typedef int (*sof_diff_traverse_func_t)(const sof_diff_edit_t *edit, void *ctx);

/**
 * @brief A diff: the edit script of the last comparison.
 * @details The application provides the sof_diff_t (on the stack, in another
 * structure or on the heap) and sets it up with sof_diff_init(). Its fields,
 * and the edits, can be read but must not be changed by the application.
 * The edits are in one array that each comparison replaces, so a pointer to
 * an edit is good until the next sof_diff_compare(),
 * sof_diff_compare_arrays(), sof_diff_clear() or sof_diff_free(). Nothing
 * points into the sof_diff_t, so it can be moved or copied, as long as only
 * one copy is used afterwards.
 *
 * Every function accepts a NULL diff, and a diff that was freed or whose
 * sof_diff_init() failed (ready is 0), as described for each.
 *
 * sof_diff_hunk_next(), sof_diff_next() and sof_diff_traverse() only read
 * the diff, and take a const diff.
 */
typedef struct sof_diff_t {
    /// @brief The edits, count of them, in order, or NULL while there are
    /// none. Equal runs are as long as they can be, and between two of them
    /// there is a delete, an insert, or a delete and then an insert.
    sof_diff_edit_t *edits;
    /// @brief The number of edits.
    size_t count;
    /// @brief The number of edits the array has room for.
    size_t capacity;
    /// @brief The length of the first sequence of the last comparison.
    size_t a_count;
    /// @brief The length of the second sequence of the last comparison.
    size_t b_count;
    /// @brief The number of elements deleted from the first sequence.
    size_t deleted;
    /// @brief The number of elements inserted from the second sequence.
    size_t inserted;
    /// @brief The memory functions the diff allocates with.
    sof_alloc_t alloc;
    /// @brief 1 once sof_diff_init() has succeeded, 0 when freed or failed.
    int ready;
} sof_diff_t;

/**
 * @brief Forget the last comparison, leaving an empty diff that can still be
 * used.
 * @details count, a_count, b_count, deleted and inserted become 0. The edit
 * array is kept for the next comparison.
 * @param d The diff.
 * @return SOF_DIFF_OK, or SOF_DIFF_ERROR if d is NULL or not initialized.
 */
extern sof_diff_error_t sof_diff_clear(sof_diff_t *d);

/**
 * @brief Compare two sequences through a callback, replacing the diff's edit
 * script with theirs.
 * @details eq_func is called with indexes into the two sequences, which the
 * library never sees. The script is a shortest one, with deleted + inserted
 * as small as it can be, unless limit stops the search early: then each
 * split of the problem that takes more than limit steps settles for the
 * best place it has reached, and the script may be longer, though it is
 * still correct. Common elements at the start and end are matched before
 * anything is allocated. The memory used, beyond the edits, is about
 * 2 * sizeof(ptrdiff_t) + 1 bytes per element of the two sequences, and is
 * freed before the call returns.
 * @param d The diff.
 * @param a_count The length of the first sequence.
 * @param b_count The length of the second sequence.
 * @param eq_func Says whether an element of the first equals one of the
 * second.
 * @param ctx The context pointer passed to every call of eq_func.
 * @param limit The number of edit steps each split searches before giving
 * up on the shortest script; SOF_DIFF_AUTO chooses one from the lengths, as
 * GNU diff does, and SOF_DIFF_MINIMAL never gives up.
 * @return SOF_DIFF_OK, SOF_DIFF_NO_MEM if memory couldn't be allocated, or
 * SOF_DIFF_ERROR if eq_func is NULL, a_count + b_count is more than
 * PTRDIFF_MAX / 2, or d is NULL or not initialized. On failure the diff is
 * left empty, as by sof_diff_clear().
 */
extern sof_diff_error_t sof_diff_compare(sof_diff_t *d, size_t a_count, size_t b_count, sof_diff_equal_func_t eq_func, void *ctx, size_t limit);

/**
 * @brief Compare two arrays of fixed-size elements, byte by byte.
 * @details The same as sof_diff_compare(), with elements equal when their
 * element_size bytes are. Arrays of hashes, of interned string pointers or
 * of characters can be compared this way without a callback.
 * @param d The diff.
 * @param a The first array, a_count elements; may be NULL if a_count is 0.
 * @param a_count The number of elements in a.
 * @param b The second array, b_count elements; may be NULL if b_count is 0.
 * @param b_count The number of elements in b.
 * @param element_size The size of each element in bytes.
 * @param limit As for sof_diff_compare().
 * @return SOF_DIFF_OK, SOF_DIFF_NO_MEM if memory couldn't be allocated, or
 * SOF_DIFF_ERROR if element_size is 0, a or b is NULL with a count that
 * isn't, the counts are too large, as for sof_diff_compare(), or d is NULL
 * or not initialized. On failure the diff is left empty.
 */
extern sof_diff_error_t sof_diff_compare_arrays(sof_diff_t *d, const void *a, size_t a_count, const void *b, size_t b_count, size_t element_size, size_t limit);

/**
 * @brief Release the diff's memory.
 * @details The sof_diff_t itself isn't freed (it belongs to the caller); it
 * is left empty, and acts like a diff whose sof_diff_init() failed until it
 * is initialized again.
 * @param d The diff.
 * @return SOF_DIFF_OK, or SOF_DIFF_ERROR if d is NULL or not initialized.
 */
extern sof_diff_error_t sof_diff_free(sof_diff_t *d);

/**
 * @brief Return the next group of changes, with context around them.
 * @details Walks the changes of the edit script without a callback:
 * @code
 * size_t position = 0;
 * sof_diff_hunk_t hunk;
 * while (sof_diff_hunk_next(d, 3, &position, &hunk) != NULL) { ... }
 * @endcode
 * Each hunk has up to context equal elements before its first change and
 * after its last. Changes separated by no more than 2 * context equal
 * elements are in the same hunk, so hunks never overlap. Identical
 * sequences have no hunks.
 * @param d The diff.
 * @param context The number of equal elements to show around the changes.
 * @param position Where the loop is, starting at 0; updated on each call.
 * Only meaningful to this function.
 * @param hunk Where to store the hunk.
 * @return hunk, or NULL when there are no more hunks, or position or hunk is
 * NULL, or d is NULL or not initialized; hunk is unchanged then.
 */
extern sof_diff_hunk_t *sof_diff_hunk_next(const sof_diff_t *d, size_t context, size_t *position, sof_diff_hunk_t *hunk);

/**
 * @brief Initialize a diff in a sof_diff_t the caller provides.
 * @details Allocates nothing; the first comparison does.
 * @param d The diff to initialize.
 * @param alloc The memory functions for the edits and the comparisons' work
 * space, or NULL for the standard functions. The diff keeps a copy, so it
 * can be on the stack.
 * @return SOF_DIFF_OK, or SOF_DIFF_ERROR if d is NULL or alloc has a malloc
 * but no free; on failure the diff is left empty and not initialized.
 */
extern sof_diff_error_t sof_diff_init(sof_diff_t *d, const sof_alloc_t *alloc);

/**
 * @brief Return the next edit.
 * @details Walks the edit script from first to last without a callback:
 * @code
 * size_t position = 0;
 * const sof_diff_edit_t *e;
 * while ((e = sof_diff_next(d, &position)) != NULL) { ... }
 * @endcode
 * @param d The diff.
 * @param position Where the loop is, starting at 0; updated on each call.
 * It is the index of the edit returned, plus 1.
 * @return The next edit, or NULL when there are no more, position is NULL,
 * or d is NULL or not initialized.
 */
extern const sof_diff_edit_t *sof_diff_next(const sof_diff_t *d, size_t *position);

/**
 * @brief Visit the edits from first to last.
 * @details cb is called with each edit and ctx, unless it is NULL, in which
 * case nothing is visited. If cb returns a non-zero value, the traversal
 * stops and returns that value.
 * @param d The diff.
 * @param cb The callback function to be called for each edit.
 * @param ctx The context pointer passed to every call of cb.
 * @return 0 if every edit was visited, the callback's non-zero value if it
 * stopped the traversal, or -1 if d is NULL or not initialized.
 */
extern int sof_diff_traverse(const sof_diff_t *d, sof_diff_traverse_func_t cb, void *ctx);

#endif // SOF_DIFF_H
