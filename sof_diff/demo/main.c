/**
 * @file main.c
 * @author Warren Mann (warren@nonvol.io)
 * @brief Compares two text files line by line and prints their
 * differences, in diff's normal format or as a unified diff.
 * @details
 *
 *     diff [-h] [-b] [-d] [-i] [-q] [-u] [-U lines] [-w] file1 file2
 *
 * Either file may be "-", for standard input. Each line is interned in a
 * string pool, as -b, -i and -w have changed it, so lines compare by
 * pointer; sof_diff finds the edit script and groups it into hunks. Exits
 * with 0 if the files are the same, 1 if they differ and 2 on trouble, as
 * diff does. Its options are read with sof_copt.
 * @version 0.0.1
 * @date 2026-11-29
 * @copyright Copyright (c) 2026
 */

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sof_alloc.h"
#include "sof_copt.h"
#include "sof_diff.h"
#include "sof_intern.h"
#include "sof_string.h"
#include "sof_vector.h"

/// @brief The size of each piece of a file read.
#define READ_SIZE 65536

/// @brief The lines of context -u shows.
#define DEFAULT_CONTEXT 3

/// @brief A code the validate callbacks return, which sof_copt keeps in the
/// option's stop_value: its argument is wrong. The callback has printed why.
#define BAD_ARGUMENT 1

/// @brief Where a line is in its file's text: length counts its newline, if
/// it has one; only the last line can be without.
typedef struct line_t {
    size_t offset;
    size_t length;
} line_t;

/// @brief A file being compared.
typedef struct file_t {
    /// @brief Its name, as given, or "-".
    const char *path;
    /// @brief Its whole text.
    sof_string_t text;
    /// @brief Where each line is in text.
    sof_vector_t lines;
    /// @brief Each line's key: the line as the options change it, interned,
    /// so equal keys are the same pointer.
    sof_vector_t keys;
} file_t;

/// @brief What the options ask for.
typedef struct settings_t {
    /// @brief Unified output, with this many lines of context.
    int unified;
    size_t context;
} settings_t;

static int build_keys(file_t *f, sof_intern_t *pool, sof_string_t *scratch);
static int context_validate(sof_copt_t *option, void *ctx);
static void file_free(file_t *f);
static int file_read(file_t *f, const char *path);
static int is_blank(char c);
static const char *name_of(const char *path);
static void print_line(const file_t *f, size_t index, char prefix);
static void print_normal(const sof_diff_t *d, const file_t *a, const file_t *b);
static void print_range(size_t index, size_t count, char separator, int unified);
static void print_unified(const sof_diff_t *d, const file_t *a, const file_t *b, size_t context);
static void usage(FILE *stream);

static sof_copt_t opt_help = {
    .option = "-h",
    .description = "print this help and exit",
};

static sof_copt_t opt_space_change = {
    .option = "-b",
    .description = "ignore changes in the amount of white space, and white space at line ends",
};

static sof_copt_t opt_minimal = {
    .option = "-d",
    .description = "find the smallest set of changes, however long it takes",
};

static sof_copt_t opt_case = {
    .option = "-i",
    .description = "ignore case: fold ASCII letters to lowercase",
};

static sof_copt_t opt_brief = {
    .option = "-q",
    .description = "say only whether the files differ",
};

static sof_copt_t opt_unified = {
    .option = "-u",
    .description = "print a unified diff, with 3 lines of context",
};

static sof_copt_t opt_context = {
    .option = "-U",
    .description = "print a unified diff, with this many lines of context",
    .type = SOF_COPT_ARG_REQUIRED,
    .validate = context_validate,
};

static sof_copt_t opt_all_space = {
    .option = "-w",
    .description = "ignore all white space",
};

SOF_COPT_OPTIONS static sof_copt_t *options[] = {
    &opt_help,
    &opt_space_change,
    &opt_minimal,
    &opt_case,
    &opt_brief,
    &opt_unified,
    &opt_context,
    &opt_all_space,
};

/// @brief Splits f's text into lines and gives each its key: the line,
/// changed as -b, -i and -w ask, interned in pool. scratch holds the
/// changed line.
/// @return 0, or 1 if memory ran out.
static int build_keys(file_t *f, sof_intern_t *pool, sof_string_t *scratch) {
    const char *text = f->text.data;
    size_t length = f->text.length;
    for (size_t start = 0; start < length;) {
        const char *newline = memchr(text + start, '\n', length - start);
        line_t line = {start, newline != NULL ? (size_t)(newline - text) + 1 - start : length - start};
        if (sof_vector_push(&f->lines, &line) != SOF_VECTOR_OK) {
            return 1;
        }
        start += line.length;
    }
    int changed = opt_space_change.present || opt_case.present || opt_all_space.present;
    for (size_t i = 0; i < f->lines.count; i++) {
        const line_t *line = sof_vector_at(&f->lines, i);
        const char *s = text + line->offset;
        size_t n = line->length;
        if (changed) {
            int has_newline = n > 0 && s[n - 1] == '\n';
            size_t end = n - (has_newline ? 1 : 0);
            sof_string_clear(scratch);
            int pending_space = 0;
            for (size_t k = 0; k < end; k++) {
                char c = s[k];
                if (is_blank(c)) {
                    pending_space = opt_space_change.present && !opt_all_space.present;
                    continue;
                }
                // Under -b, a run of white space before a character counts
                // as one space; at the end of the line, as none.
                if (pending_space && sof_string_append_char(scratch, ' ') != SOF_STRING_OK) {
                    return 1;
                }
                pending_space = 0;
                if (opt_case.present && c >= 'A' && c <= 'Z') {
                    c = (char)(c - 'A' + 'a');
                }
                if (sof_string_append_char(scratch, c) != SOF_STRING_OK) {
                    return 1;
                }
            }
            if (has_newline && sof_string_append_char(scratch, '\n') != SOF_STRING_OK) {
                return 1;
            }
            s = scratch->data;
            n = scratch->length;
        }
        const char *key = sof_intern_string(pool, s, n, NULL);
        if (key == NULL || sof_vector_push(&f->keys, &key) != SOF_VECTOR_OK) {
            return 1;
        }
    }
    return 0;
}

/// @brief Reads the argument of -U.
static int context_validate(sof_copt_t *option, void *ctx) {
    settings_t *settings = ctx;
    const char *s = option->value;
    char *end = NULL;
    unsigned long long value = 0;
    errno = 0;
    if (*s >= '0' && *s <= '9') {
        value = strtoull(s, &end, 10);
    }
    if (end == NULL || *end != '\0' || errno != 0 || value > SIZE_MAX / 4) {
        fprintf(stderr, "%s needs a number of lines, 0 or more, not \"%s\"\n", option->option, s);
        return BAD_ARGUMENT;
    }
    settings->unified = 1;
    settings->context = (size_t)value;
    return 0;
}

/// @brief Releases what file_read() and build_keys() allocated.
static void file_free(file_t *f) {
    sof_string_free(&f->text);
    sof_vector_free(&f->lines);
    sof_vector_free(&f->keys);
}

/// @brief Sets up f and reads the whole of the file at path, or standard
/// input for "-", into its text.
/// @return 0, or 1 if it couldn't be read, after printing why.
static int file_read(file_t *f, const char *path) {
    memset(f, 0, sizeof(*f));
    f->path = path;
    if (sof_string_init(&f->text, READ_SIZE, NULL) != SOF_STRING_OK || sof_vector_init(&f->lines, sizeof(line_t), 0, NULL, NULL, NULL) != SOF_VECTOR_OK || sof_vector_init(&f->keys, sizeof(const char *), 0, NULL, NULL, NULL) != SOF_VECTOR_OK) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    int is_stdin = strcmp(path, "-") == 0;
#ifdef _WIN32
    if (is_stdin) {
        _setmode(_fileno(stdin), _O_BINARY);
    }
#endif
    FILE *in = is_stdin ? stdin : fopen(path, "rb");
    if (in == NULL) {
        fprintf(stderr, "error opening %s: %s\n", path, strerror(errno));
        return 1;
    }
    int rc = 0;
    for (;;) {
        char *place = sof_string_reserve(&f->text, READ_SIZE);
        if (place == NULL) {
            fprintf(stderr, "out of memory reading %s\n", name_of(path));
            rc = 1;
            break;
        }
        size_t got = fread(place, 1, READ_SIZE, in);
        sof_string_commit(&f->text, got);
        if (got < READ_SIZE) {
            break;
        }
    }
    if (rc == 0 && ferror(in)) {
        fprintf(stderr, "error reading %s\n", name_of(path));
        rc = 1;
    }
    if (!is_stdin) {
        fclose(in);
    }
    return rc;
}

/// @brief Returns 1 if c is white space within a line.
static int is_blank(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
}

/// @brief Returns a file's name for messages: "standard input" for "-".
static const char *name_of(const char *path) {
    return strcmp(path, "-") == 0 ? "standard input" : path;
}

/// @brief Prints line index of f after prefix, as it is in the file, and
/// diff's note if it has no newline.
static void print_line(const file_t *f, size_t index, char prefix) {
    const line_t *line = sof_vector_at(&f->lines, index);
    const char *s = f->text.data + line->offset;
    putchar(prefix);
    if (prefix != ' ' && prefix != '+' && prefix != '-') {
        putchar(' ');
    }
    fwrite(s, 1, line->length, stdout);
    if (line->length == 0 || s[line->length - 1] != '\n') {
        fputs("\n\\ No newline at end of file\n", stdout);
    }
}

/// @brief Prints the differences in diff's normal format: each change as a
/// command such as "3,5c3,4", the lines taken out after "<", a line "---"
/// if there are both, and the lines put in after ">".
static void print_normal(const sof_diff_t *d, const file_t *a, const file_t *b) {
    size_t position = 0;
    sof_diff_hunk_t hunk;
    while (sof_diff_hunk_next(d, 0, &position, &hunk) != NULL) {
        char command = hunk.a_count == 0 ? 'a' : hunk.b_count == 0 ? 'd' : 'c';
        print_range(hunk.a_index, hunk.a_count, ',', 0);
        putchar(command);
        print_range(hunk.b_index, hunk.b_count, ',', 0);
        putchar('\n');
        for (size_t i = 0; i < hunk.a_count; i++) {
            print_line(a, hunk.a_index + i, '<');
        }
        if (command == 'c') {
            fputs("---\n", stdout);
        }
        for (size_t i = 0; i < hunk.b_count; i++) {
            print_line(b, hunk.b_index + i, '>');
        }
    }
}

/// @brief Prints the lines count lines from index (counting from 0) cover,
/// counting from 1: "4", "4,6", or for no lines, the line before them. A
/// unified range is the first line and the count instead, "4,3", with the
/// count left out when it is 1.
static void print_range(size_t index, size_t count, char separator, int unified) {
    if (unified) {
        if (count == 1) {
            printf("%zu", index + 1);
        } else {
            printf("%zu%c%zu", count == 0 ? index : index + 1, separator, count);
        }
    } else if (count == 0) {
        printf("%zu", index);
    } else if (count == 1) {
        printf("%zu", index + 1);
    } else {
        printf("%zu%c%zu", index + 1, separator, index + count);
    }
}

/// @brief Prints a unified diff: a header naming the files, then each hunk
/// as an "@@ -a,b +c,d @@" line and its lines, unchanged ones after a
/// space, taken out after "-" and put in after "+".
static void print_unified(const sof_diff_t *d, const file_t *a, const file_t *b, size_t context) {
    size_t position = 0;
    sof_diff_hunk_t hunk;
    printf("--- %s\n+++ %s\n", a->path, b->path);
    while (sof_diff_hunk_next(d, context, &position, &hunk) != NULL) {
        fputs("@@ -", stdout);
        print_range(hunk.a_index, hunk.a_count, ',', 1);
        fputs(" +", stdout);
        print_range(hunk.b_index, hunk.b_count, ',', 1);
        fputs(" @@\n", stdout);
        for (size_t k = hunk.first; k < hunk.end; k++) {
            const sof_diff_edit_t *e = &d->edits[k];
            if (e->op == SOF_DIFF_DELETE) {
                for (size_t i = 0; i < e->count; i++) {
                    print_line(a, e->a_index + i, '-');
                }
            } else if (e->op == SOF_DIFF_INSERT) {
                for (size_t i = 0; i < e->count; i++) {
                    print_line(b, e->b_index + i, '+');
                }
            } else {
                // Only the part of an equal run inside the hunk is context.
                size_t from = e->a_index > hunk.a_index ? e->a_index : hunk.a_index;
                size_t to = e->a_index + e->count < hunk.a_index + hunk.a_count ? e->a_index + e->count : hunk.a_index + hunk.a_count;
                for (size_t i = from; i < to; i++) {
                    print_line(a, i, ' ');
                }
            }
        }
    }
}

/// @brief Prints the usage message, with the options sof_copt knows.
static void usage(FILE *stream) {
    fprintf(stream, "usage: diff [-h] [-b] [-d] [-i] [-q] [-u] [-U lines] [-w] file1 file2\n");
    sof_copt_print(stream);
    fprintf(stream,
        "Compares two text files line by line and prints the lines that differ, in\n"
        "diff's normal format or, with -u or -U, as a unified diff. Either file may be\n"
        "\"-\", for standard input. Exits with 0 if the files are the same, 1 if they\n"
        "differ, and 2 if something went wrong.\n");
}

int main(int ac, char **av) {
    settings_t settings = {0, DEFAULT_CONTEXT};
    int first;
    sof_copt_t *option;
    sof_copt_error_t err = sof_copt_parse(ac, av, &settings, &first, &option);
    switch (err) {
    case SOF_COPT_OK:
        break;
    case SOF_COPT_NO_MATCH:
        fprintf(stderr, "unknown option %s\n", av[first]);
        usage(stderr);
        return 2;
    case SOF_COPT_MISSING_ARGUMENT:
        fprintf(stderr, "%s needs an argument\n", option->option);
        usage(stderr);
        return 2;
    case SOF_COPT_UNEXPECTED_ARGUMENT:
        fprintf(stderr, "%s takes no argument\n", option->option);
        usage(stderr);
        return 2;
    case SOF_COPT_STOPPED:
        return 2;
    default:
        fprintf(stderr, "can't read the options (error %d)\n", (int)err);
        return 2;
    }
    if (opt_help.present) {
        usage(stdout);
        return 0;
    }
    if (ac - first != 2) {
        fprintf(stderr, "diff needs two files\n");
        usage(stderr);
        return 2;
    }
    if (opt_unified.present) {
        settings.unified = 1;
    }

    if (strcmp(av[first], "-") == 0 && strcmp(av[first + 1], "-") == 0) {
        return 0;
    }

    file_t a, b;
    int rc = file_read(&a, av[first]);
    rc |= file_read(&b, av[first + 1]);
    if (rc != 0) {
        file_free(&a);
        file_free(&b);
        return 2;
    }

    // Files with NUL bytes are binary, and are only said to differ or not.
    if (memchr(a.text.data, '\0', a.text.length) != NULL || memchr(b.text.data, '\0', b.text.length) != NULL) {
        int same = a.text.length == b.text.length && memcmp(a.text.data, b.text.data, a.text.length) == 0;
        if (!same) {
            printf("Binary files %s and %s differ\n", a.path, b.path);
        }
        file_free(&a);
        file_free(&b);
        return same ? 0 : 1;
    }

    sof_intern_t pool;
    sof_string_t scratch;
    sof_diff_t d;
    rc = 2;
    if (sof_intern_init(&pool, 0, NULL) != SOF_INTERN_OK) {
        fprintf(stderr, "out of memory\n");
        file_free(&a);
        file_free(&b);
        return 2;
    }
    sof_string_init(&scratch, 0, NULL);
    sof_diff_init(&d, NULL);
    if (build_keys(&a, &pool, &scratch) != 0 || build_keys(&b, &pool, &scratch) != 0) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }
    sof_diff_error_t diff_err = sof_diff_compare_arrays(&d, a.keys.elements, a.keys.count, b.keys.elements, b.keys.count, sizeof(const char *), opt_minimal.present ? SOF_DIFF_MINIMAL : SOF_DIFF_AUTO);
    if (diff_err != SOF_DIFF_OK) {
        fprintf(stderr, diff_err == SOF_DIFF_NO_MEM ? "out of memory\n" : "can't compare the files\n");
        goto done;
    }
    rc = d.deleted + d.inserted == 0 ? 0 : 1;
    if (rc == 1) {
        if (opt_brief.present) {
            printf("Files %s and %s differ\n", a.path, b.path);
        } else if (settings.unified) {
            print_unified(&d, &a, &b, settings.context);
        } else {
            print_normal(&d, &a, &b);
        }
    }
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "error writing the differences\n");
        rc = 2;
    }

done:
    sof_diff_free(&d);
    sof_string_free(&scratch);
    sof_intern_free(&pool);
    file_free(&a);
    file_free(&b);
    return rc;
}
