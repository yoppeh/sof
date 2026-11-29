# sof_diff

The differences between two sequences, as an edit script, in c.

The library has a `sof_diff_t` type that holds the edit script of a comparison. The application provides the `sof_diff_t` (on the stack, inside another structure or on the heap) and sets it up with `sof_diff_init()`, which takes an optional allocator. `sof_diff_compare()` compares two sequences of any kind through a callback that says whether an element of the first equals one of the second, and `sof_diff_compare_arrays()` compares two arrays of fixed-size elements byte by byte, such as characters, hashes or interned string pointers. Either replaces the diff's script with a list of edits, each a run of elements that are equal, deleted from the first sequence or inserted from the second, which the application can read from `edits`. `sof_diff_next()` steps through the edits, as `sof_diff_traverse()` does with a callback, and `sof_diff_hunk_next()` groups the changes with lines of context around them, as a unified diff shows them. `sof_diff_clear()` forgets the script, and `sof_diff_free()` releases the diff's memory once the application is finished with it.

The comparison is Myers' O(ND) algorithm, from "An O(ND) Difference Algorithm and Its Variations" (1986), in linear space, in the form GNU diff uses. The elements the sequences start and end with in common are matched first. What is left is split at the middle of a shortest edit path, found by searching forward from its start and backward from its end at once, and the two halves are solved in turn. The time this takes grows with the lengths of the sequences times the number of edits, so it is fast for similar sequences and slow for very different ones. A limit on each split's search, chosen from the lengths by default as GNU diff chooses it, has the split settle for the furthest point it has reached once the search goes on longer, so very different sequences take far less time, and the script, still correct, may be a little longer than the shortest. **SOF_DIFF_MINIMAL** always finds a shortest script. Beyond the edits, a comparison uses about 2 × `sizeof(ptrdiff_t)` + 1 bytes for each element of the two sequences that isn't in the common start and end, which it frees before it returns.

The library's demo is the [diff](demo/) program in _demo/_, which compares two text files line by line and prints their differences in diff's normal format or as a unified diff. The tests are in _test.c_, a program of their own that the Makefile builds and runs, using the harness the collection's tests share in [../test/](../test/). All sof_diff declarations are in _sof_diff.h_. Memory is allocated through the [sof_alloc](../sof_alloc/) library in _../sof_alloc/_ (_sof_alloc.c_ and _sof_alloc.h_). Beyond that, the library needs nothing but the c standard library.

    sof_diff_t d;
    sof_diff_init(&d, NULL);                                      // no allocator: the standard functions
    sof_diff_compare_arrays(&d, "abcd", 4, "abxd", 4, 1, SOF_DIFF_AUTO);   // equal 2, delete 1, insert 1, equal 1
    size_t position = 0;
    const sof_diff_edit_t *e;
    while ((e = sof_diff_next(&d, &position)) != NULL) {
        printf("%d %zu %zu %zu\n", e->op, e->a_index, e->b_index, e->count);
    }
    sof_diff_hunk_t hunk;
    position = 0;
    while (sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL) {   // changes with 3 elements of context
        ...                                                       // print edits hunk.first to hunk.end
    }
    sof_diff_free(&d);                                            // releases the edits

## Building

    make             # compiles the library and builds ./test and the demo, demo/diff
    make check       # builds and runs the tests
    make sanitize    # runs the tests with AddressSanitizer and UndefinedBehaviorSanitizer
    make memcheck    # runs the tests under valgrind (Linux)
    make debug=1     # builds with debug info and without optimization

The tests check each function, including that every script turns the first sequence into the second, with equal runs that really are equal. They check that the scripts of hundreds of random pairs, edited copies and unrelated strings over small alphabets, are as short as the longest common subsequence, found by dynamic programming, says they can be, with **SOF_DIFF_MINIMAL** and **SOF_DIFF_AUTO**, and that small limits give correct scripts that are no shorter. They check hunks against hand-worked examples and, for random diffs, that the hunks hold every change and don't overlap; they also check the **NULL** and freed cases, early stops, and that failing each allocation in turn leaves the diff empty and usable, with nothing leaked.

To use the library in another project, copy _sof_diff.c_ and _sof_diff.h_, and _sof_alloc.c_ and _sof_alloc.h_ from _../sof_alloc/_, into it and compile the _.c_ files with the project's own sources. To build its tests there too, copy _test.c_, and _test.h_ from _../test/_, and compile _test.c_, _sof_diff.c_ and _sof_alloc.c_ with _-pthread_.

## Edits and hunks

The script is a list of `sof_diff_edit_t`, in order. Each starts where the one before it ended: an equal run covers `count` elements of both sequences from `a_index` and `b_index`, a delete `count` elements of the first from `a_index`, and an insert `count` elements of the second from `b_index`. A delete's `b_index` is where the second sequence is at that point, and an insert's `a_index` where the first is. Equal runs are never next to each other, and between two of them there is a delete, an insert, or a delete and then an insert, so a replaced element is a delete followed by an insert. Identical sequences give one equal run, two empty ones no edits at all, and `deleted` + `inserted` is the length of the script.

A hunk, from `sof_diff_hunk_next()`, is a group of changes with up to _context_ equal elements before and after. Changes with no more than 2 × _context_ equal elements between them are in the same hunk, so hunks never overlap; with a _context_ of **0**, each run of changes is a hunk of its own. Its `a_index`, `a_count`, `b_index` and `b_count` are what a unified diff's `@@ -a,b +c,d @@` line shows, counting from **0**, and its edits are those from `first` up to, but not including, `end`. The first and last of those may be equal runs that reach beyond the hunk, of which only the context inside it belongs to the hunk, so a printer clips them:

    for (size_t k = hunk.first; k < hunk.end; k++) {
        const sof_diff_edit_t *e = &d.edits[k];
        if (e->op == SOF_DIFF_EQUAL) {
            size_t from = e->a_index > hunk.a_index ? e->a_index : hunk.a_index;
            size_t to = e->a_index + e->count < hunk.a_index + hunk.a_count ? e->a_index + e->count : hunk.a_index + hunk.a_count;
            ...                                       // context: elements from to to of the first sequence
        } else if (e->op == SOF_DIFF_DELETE) {
            ...                                       // e->count elements of the first, from e->a_index
        } else {
            ...                                       // e->count elements of the second, from e->b_index
        }
    }

To compare text by lines, give each line a key that is equal exactly when the lines are, so the many comparisons the search makes are cheap: an interned pointer, as the demo makes with [sof_intern](../sof_intern/), or a line number in a table of distinct lines. Hashes alone can collide, so two different lines could be taken as equal.

## Functions

`sof_diff_error_t sof_diff_init(sof_diff_t *d, const sof_alloc_t *alloc)`

Initialize the diff _d_ the caller provides. _alloc_ is the allocator for the edits and the comparisons' work space; **NULL** means the standard functions (see [sof_alloc](../sof_alloc/)). It is copied into the diff, so it can be on the stack. Nothing is allocated until the first comparison. Returns **SOF_DIFF_OK**, or **SOF_DIFF_ERROR** if _d_ is **NULL** or _alloc_ has a _malloc_ but no _free_ or _free_sized_. On failure the diff is left empty and not initialized.

`sof_diff_error_t sof_diff_compare(sof_diff_t *d, size_t a_count, size_t b_count, sof_diff_equal_func_t eq_func, void *ctx, size_t limit)`

Compare a sequence of _a_count_ elements with one of _b_count_, replacing the diff's edits with the script that turns the first into the second. The library never sees the elements: _eq_func_ is called with an index into each sequence and _ctx_, and says whether those two elements are equal. It is called many times, in any order, so it should be quick. _limit_ is the number of edit steps each split of the problem searches before settling for the furthest point it has reached: **SOF_DIFF_AUTO** chooses about the square root of the sequences' total length, but at least 4096, as GNU diff does, and **SOF_DIFF_MINIMAL** never settles, so the script is always a shortest one. With any limit the script is correct. Sequences whose differences take fewer steps than the limit get a shortest script whatever it is. `a_count`, `b_count`, `deleted` and `inserted` are set with the edits. Returns **SOF_DIFF_OK**, **SOF_DIFF_NO_MEM** if memory couldn't be allocated, or **SOF_DIFF_ERROR** if _eq_func_ is **NULL**, _a_count_ + _b_count_ is more than `PTRDIFF_MAX` / 2, or _d_ is **NULL** or not initialized. On failure the diff is left empty, as by `sof_diff_clear()`.

`sof_diff_error_t sof_diff_compare_arrays(sof_diff_t *d, const void *a, size_t a_count, const void *b, size_t b_count, size_t element_size, size_t limit)`

Compare the array _a_ of _a_count_ elements with the array _b_ of _b_count_, as `sof_diff_compare()` does, taking two elements as equal when their _element_size_ bytes are. Elements of 1, 4 and 8 bytes are compared directly, and others with `memcmp()`; neither array need be aligned. Either array may be **NULL** if its count is **0**. Returns as `sof_diff_compare()` does, with **SOF_DIFF_ERROR** also if _element_size_ is **0**, or _a_ or _b_ is **NULL** with a count that isn't.

`const sof_diff_edit_t *sof_diff_next(const sof_diff_t *d, size_t *position)`

Return the next edit of the script. Starting with _position_ at **0**, this visits every edit in order without a callback:

    size_t position = 0;
    const sof_diff_edit_t *e;
    while ((e = sof_diff_next(&d, &position)) != NULL) { ... }

_position_ is the index of the edit returned, plus **1**. Returns **NULL** when there are no more edits, or _position_ is **NULL**.

`int sof_diff_traverse(const sof_diff_t *d, sof_diff_traverse_func_t cb, void *ctx)`

Visit every edit from first to last, calling _cb_ with each and _ctx_. A **NULL** _cb_ visits nothing. If the callback returns a non-zero value, the traversal stops and returns that value. Otherwise **0** is returned once every edit has been visited, or **-1** if _d_ is **NULL** or not initialized.

`sof_diff_hunk_t *sof_diff_hunk_next(const sof_diff_t *d, size_t context, size_t *position, sof_diff_hunk_t *hunk)`

Store the next group of changes in _hunk_, with up to _context_ equal elements around them (see Edits and hunks). Starting with _position_ at **0**, this visits every hunk in order:

    size_t position = 0;
    sof_diff_hunk_t hunk;
    while (sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL) { ... }

_position_ is only meaningful to this function. Identical sequences have no hunks. Returns _hunk_, or **NULL**, leaving _hunk_ unchanged, when there are no more hunks, or _position_ or _hunk_ is **NULL**.

`sof_diff_error_t sof_diff_clear(sof_diff_t *d)`

Forget the last comparison, leaving an empty diff that can still be used: `count`, `a_count`, `b_count`, `deleted` and `inserted` become **0**. The edit array is kept for the next comparison. Returns **SOF_DIFF_OK**, or **SOF_DIFF_ERROR** if _d_ is **NULL** or not initialized.

`sof_diff_error_t sof_diff_free(sof_diff_t *d)`

Release the edit array. The `sof_diff_t` itself belongs to the caller and isn't freed; it is left empty. Returns **SOF_DIFF_OK**, or **SOF_DIFF_ERROR** if _d_ is **NULL** or not initialized.

Every function accepts a **NULL** _d_: `sof_diff_next()` and `sof_diff_hunk_next()` return **NULL**, `sof_diff_traverse()` returns **-1**, and the others return **SOF_DIFF_ERROR**. A diff that was freed, or whose `sof_diff_init()` failed, is treated the same way: it has no edits, and comparing fails, until it is initialized again.

## Types

    typedef enum sof_diff_error_t {
        SOF_DIFF_OK = 0,
        SOF_DIFF_NO_MEM,
        SOF_DIFF_NO_MATCH,
        SOF_DIFF_ERROR,
    } sof_diff_error_t;

**SOF_DIFF_NO_MATCH** is there for the collection's common order of codes; no function returns it.

    typedef enum sof_diff_op_t {
        SOF_DIFF_EQUAL = 0,         // elements the same in both sequences
        SOF_DIFF_DELETE,            // elements of the first that aren't in the second
        SOF_DIFF_INSERT,            // elements of the second that aren't in the first
    } sof_diff_op_t;

    typedef struct sof_diff_edit_t {
        sof_diff_op_t op;
        size_t a_index;             // where the edit starts in the first sequence
        size_t b_index;             // where the edit starts in the second sequence
        size_t count;               // elements in the run, at least 1
    } sof_diff_edit_t;

    typedef struct sof_diff_hunk_t {
        size_t a_index;             // where the hunk starts in the first sequence
        size_t a_count;             // elements of the first sequence in it
        size_t b_index;             // where the hunk starts in the second sequence
        size_t b_count;             // elements of the second sequence in it
        size_t first;               // index of its first edit
        size_t end;                 // index after its last edit
    } sof_diff_hunk_t;

A hunk is filled in by `sof_diff_hunk_next()` in a `sof_diff_hunk_t` the application provides, and is the application's to keep.

    typedef struct sof_diff_t {
        sof_diff_edit_t *edits;     // count edits, in order; NULL until the first is made
        size_t count;               // number of edits
        size_t capacity;            // number of edits the array has room for
        size_t a_count;             // length of the first sequence compared
        size_t b_count;             // length of the second sequence compared
        size_t deleted;             // elements deleted from the first
        size_t inserted;            // elements inserted from the second
        sof_alloc_t alloc;          // copy of the allocator; zeroed for the standard functions
        int ready;                  // 1 once initialized, 0 when freed or init failed
    } sof_diff_t;

The fields of `sof_diff_t`, and the edits, can be read but should not be changed by the application. Each comparison reuses or reallocates the edit array, so a pointer to an edit is good only until the next `sof_diff_compare()`, `sof_diff_compare_arrays()`, `sof_diff_clear()` or `sof_diff_free()`; an index into `edits` names the same edit until then too. Nothing points into the `sof_diff_t` itself, so it can be moved or copied, as long as only one copy is used afterwards.

    typedef int (*sof_diff_equal_func_t)(size_t a_index, size_t b_index, void *ctx)

Says whether element _a_index_ of the first sequence equals element _b_index_ of the second, returning non-zero if they are equal and **0** if they differ. It must give the same answer for the same two elements every time, or the script is unspecified, though still within the sequences. It must not call into the diff. _ctx_ is the context pointer given to `sof_diff_compare()`.

    typedef int (*sof_diff_traverse_func_t)(const sof_diff_edit_t *edit, void *ctx)

Called for each _edit_ visited by `sof_diff_traverse()`, with the _ctx_ given to it. Return **0** to continue, or a non-zero value to stop the traversal early; that value is returned by `sof_diff_traverse()`. It must not call a function that changes the diff.

## Threading

The library does no locking of its own. It has no global state, so different diffs can be used on different threads freely, but a diff shared between threads needs a lock supplied by the application.

**Read-only** (any number of threads at once, as long as no thread is writing): `sof_diff_next()`, `sof_diff_hunk_next()`, `sof_diff_traverse()`, and reading the fields and edits. These functions take a `const sof_diff_t *`. Each reader keeps its own _position_ and `sof_diff_hunk_t`.

**Writes** (one thread, with no readers): `sof_diff_init()`, `sof_diff_compare()`, `sof_diff_compare_arrays()`, `sof_diff_clear()` and `sof_diff_free()`.

A script computed once and then read by several threads, such as one printed in several formats at once, suits a readers-writer lock:

    // Reader
    pthread_rwlock_rdlock(&lock);
    size_t position = 0;
    sof_diff_hunk_t hunk;
    while (sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL) {
        print_hunk(&d, &hunk);                  // only while the lock is held
    }
    pthread_rwlock_unlock(&lock);

    // Writer
    pthread_rwlock_wrlock(&lock);
    sof_diff_compare(&d, a_count, b_count, lines_equal, &files, SOF_DIFF_AUTO);
    pthread_rwlock_unlock(&lock);

Some things to watch for:

- **Edit pointers are only valid while the lock is held.** Once it is released, another thread can compare again, which replaces the edits and may move them. Copy what is needed out first.
- **The equal function runs inside the comparison, while the caller holds the lock.** It must not take the lock again, or call into the diff.
- **The sequences belong to the application.** The library reads them only through the equal function, or for `sof_diff_compare_arrays()` directly, during the call, and doesn't keep them; they must not change while a comparison runs.
