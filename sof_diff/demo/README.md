# diff

A line-by-line comparison of two text files in c, printed in diff's normal format or as a unified diff.

`diff` reads two files, or one and standard input, and prints the lines that differ. By default it prints them as diff does: each change as a command, such as `2c2` or `5a6`, saying which lines of the first file become which of the second, then the lines taken out after `<` and those put in after `>`. With `-u` or `-U`, it prints a unified diff instead, which `patch` can apply. `-b`, `-i` and `-w` ignore changes in white space or case, `-d` finds the smallest set of changes however long that takes, and `-q` says only whether the files differ. Files with a NUL byte in them are taken as binary, and are only said to differ or not.

_main.c_ is the whole program. Each file is read whole into a string, and split into lines, kept in a vector of where each starts and how long it is, its newline included. Each line is then interned in a string pool, after `-b`, `-i` and `-w` have changed it, so lines that are equal for the comparison get the same pointer, and those pointers, one per line, make a second vector for each file. `sof_diff_compare_arrays()` compares the two vectors of pointers as arrays of 8-byte elements, so each of the many comparisons the search makes is one integer comparison, however long the lines are. The changes are printed a hunk at a time from `sof_diff_hunk_next()`, which groups them with 3 lines of context, or those `-U` asks for, for a unified diff, and with none for the normal format, where each run of changes is a command of its own. A unified hunk's lines come from its edits, with the equal runs at its ends clipped to its context; the normal format's come straight from the hunk's ranges.

The differences are found by the [sof_diff](../) library in _../_ (_sof_diff.c_ and _sof_diff.h_). Lines are interned by the [sof_intern](../../sof_intern/) library in _../../sof_intern/_ (_sof_intern.c_ and _sof_intern.h_), which uses the [sof_hashmap](../../sof_hashmap/) library in _../../sof_hashmap/_ (_sof_hashmap.c_ and _sof_hashmap.h_) and the [sof_hash](../../sof_hash/) library in _../../sof_hash/_ (_sof_hash.c_, _sof_hash.h_ and _rapidhash.h_, under its own MIT license). The files are held in strings from the [sof_string](../../sof_string/) library in _../../sof_string/_ (_sof_string.c_ and _sof_string.h_), and their lines and keys in vectors from the [sof_vector](../../sof_vector/) library in _../../sof_vector/_ (_sof_vector.c_ and _sof_vector.h_), which uses the [sof_sort](../../sof_sort/) library in _../../sof_sort/_ (_sof_sort.c_ and _sof_sort.h_). Memory is allocated through the [sof_alloc](../../sof_alloc/) library in _../../sof_alloc/_ (_sof_alloc.c_ and _sof_alloc.h_). The program reads its options with the [sof_copt](../../sof_copt/) library in _../../sof_copt/_ (_sof_copt.c_ and _sof_copt.h_). Beyond those, it needs nothing but the c standard library.

    sof_intern_t pool;
    sof_intern_init(&pool, 0, NULL);
    const char *key = sof_intern_string(&pool, line, length, NULL);   // the same pointer for the same line
    sof_vector_push(&keys, &key);                                    // one key per line, for each file
    sof_diff_t d;
    sof_diff_init(&d, NULL);
    sof_diff_compare_arrays(&d, a_keys.elements, a_keys.count, b_keys.elements, b_keys.count, sizeof(const char *), SOF_DIFF_AUTO);
    sof_diff_hunk_t hunk;
    size_t position = 0;
    while (sof_diff_hunk_next(&d, 3, &position, &hunk) != NULL) {
        ...                                                          // print the hunk's lines
    }
    sof_diff_free(&d);
    sof_intern_free(&pool);

## Building

    make            # builds ./diff
    make debug=1    # builds with debug info and without optimization
    ./diff -u old.txt new.txt                                        # a unified diff
    ./diff ../../test-data/shakespeare.txt changed.txt              # what changed

`make` in the library's directory, _../_, builds it with the library, as do `make sof_diff` and `make` from the root of the project.

To build it in another project, copy _main.c_, with _sof_diff.c_ and _sof_diff.h_ from _../_, _sof_intern.c_ and _sof_intern.h_ from _../../sof_intern/_, _sof_hashmap.c_ and _sof_hashmap.h_ from _../../sof_hashmap/_, _sof_hash.c_, _sof_hash.h_ and _rapidhash.h_ from _../../sof_hash/_, _sof_string.c_ and _sof_string.h_ from _../../sof_string/_, _sof_vector.c_ and _sof_vector.h_ from _../../sof_vector/_, _sof_sort.c_ and _sof_sort.h_ from _../../sof_sort/_, _sof_alloc.c_ and _sof_alloc.h_ from _../../sof_alloc/_, and _sof_copt.c_ and _sof_copt.h_ from _../../sof_copt/_, into it.

## Usage

    diff [-h] [-b] [-d] [-i] [-q] [-u] [-U lines] [-w] file1 file2

- `-h`: print the usage message, with the list `sof_copt_print()` makes, and exit.
- `-b`: ignore changes in the amount of white space: a run of spaces, tabs, carriage returns, vertical tabs or form feeds is the same as one space, and white space at the end of a line is ignored. Lines that differ only in having white space where the other has none still differ.
- `-d`: find the smallest set of changes, with **SOF_DIFF_MINIMAL**. Without it, the search for very different files settles for a set that may be a little larger, and takes far less time.
- `-i`: ignore case: ASCII letters are folded to lowercase for the comparison. Letters outside ASCII aren't folded.
- `-q`: print only `Files file1 and file2 differ` if they do, and nothing if they don't.
- `-u`: print a unified diff, with 3 lines of context.
- `-U` _lines_: print a unified diff, with _lines_ lines of context, which may be **0**.
- `-w`: ignore all white space, as `-b` defines it.
- _file1_, _file2_: the files to compare. Either may be `-`, for standard input.

Lines are printed as they are in the files, whatever `-b`, `-i` and `-w` ignored, and from the first file for the context of a unified diff. A last line without a newline is followed by `\ No newline at end of file`, and differs from the same line with one. A unified diff's header names the files as given, without their times. It exits with **0** if the files are the same, **1** if they differ, and **2** if a file couldn't be read, memory ran out or the options are wrong.

For example, two shopping lists:

    $ printf 'apples\nbread\ncheese\neggs\nmilk\nrice\n' > old.txt
    $ printf 'apples\nbutter\ncheese\neggs\nmilk\nonions\nrice\ntea' > new.txt
    $ ./diff old.txt new.txt
    2c2
    < bread
    ---
    > butter
    5a6
    > onions
    6a8
    > tea
    \ No newline at end of file

    $ ./diff -u old.txt new.txt
    --- old.txt
    +++ new.txt
    @@ -1,6 +1,8 @@
     apples
    -bread
    +butter
     cheese
     eggs
     milk
    +onions
     rice
    +tea
    \ No newline at end of file

Comparing _../../test-data/shakespeare.txt_ (5.6 MB, 196,398 lines) with a copy in which every 97th line is changed and every 131st removed takes 0.05 seconds on an Apple M4 Max, and prints the same commands as macOS's own diff. With a sorted copy, in which nearly every line moves, it takes 1.3 seconds, against 0.7 for macOS's diff, and finds 307,880 lines taken out or put in, where macOS's diff finds 307,944. With `-d`, which finds the fewest, 307,876, it takes 51 seconds.
