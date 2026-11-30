#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "terry/terry.h"

static char *read_all(const char *path, size_t *length) {
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "rb");
    if (!f) return 0;
    size_t capacity = 1 << 14, n = 0, got;
    char *data = malloc(capacity);
    while ((got = fread(data + n, 1, capacity - n, f)) > 0) {
        n += got;
        if (n == capacity) data = realloc(data, capacity *= 2);
    }
    if (f != stdin) fclose(f);
    *length = n;
    return data;
}

static void json_escape(FILE *out, const char *s) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            fprintf(out, "\\%c", c);
        else if (c < 0x20)
            fprintf(out, "\\u%04x", c);
        else
            fputc(c, out);
    }
}

static char *default_output(const char *input) {
    size_t n = strlen(input);
    char *out = malloc(n + 5);
    strcpy(out, input);
    char *dot = strrchr(out, '.');
    char *slash = strrchr(out, '/');
    if (dot && (!slash || dot > slash)) *dot = 0;
    strcat(out, ".ter");
    return out;
}

int main(int argc, char **argv) {
    const char *input = 0, *output = 0, *listing = 0;
    int json = 0, check = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) output = argv[++i];
        else if (strcmp(argv[i], "--listing") == 0 && i + 1 < argc) listing = argv[++i];
        else if (strcmp(argv[i], "--json") == 0) json = 1;
        else if (strcmp(argv[i], "--check") == 0) check = 1;
        else if (!input) input = argv[i];
        else {
            input = 0;
            break;
        }
    }
    if (!input) {
        fputs("usage: terryc SOURCE.try [-o OUT.ter] [--listing FILE] [--json] [--check]\n", stderr);
        return 2;
    }
    size_t length;
    char *source = read_all(input, &length);
    if (!source) {
        fprintf(stderr, "terryc: cannot read %s: %s\n", input, strerror(errno));
        return 2;
    }
    terry_result r;
    int ok = terry_assemble(source, length, &r);
    if (json) {
        printf("[");
        for (size_t i = 0; i < r.diagnostic_count; i++) {
            printf("%s{\"line\":%d,\"column\":%d,\"message\":\"", i ? "," : "", r.diagnostics[i].line, r.diagnostics[i].column);
            json_escape(stdout, r.diagnostics[i].message);
            printf("\"}");
        }
        printf("]\n");
    } else {
        for (size_t i = 0; i < r.diagnostic_count; i++)
            fprintf(stderr, "%s:%d:%d: error: %s\n", input, r.diagnostics[i].line, r.diagnostics[i].column, r.diagnostics[i].message);
    }
    int status = ok ? 0 : 1;
    if (ok && !check) {
        char *path = default_output(strcmp(input, "-") == 0 ? "out.try" : input);
        if (output) path = strcpy(realloc(path, strlen(output) + 1), output);
        size_t size;
        unsigned char *bytes = tc_ter_encode(&r.program, &size);
        FILE *f = bytes ? fopen(path, "wb") : 0;
        if (!f || fwrite(bytes, 1, size, f) != size) {
            fprintf(stderr, "terryc: cannot write %s\n", path);
            status = 2;
        }
        if (f) fclose(f);
        free(bytes);
        free(path);
        if (listing && r.listing) {
            FILE *l = strcmp(listing, "-") == 0 ? stdout : fopen(listing, "w");
            if (l) {
                fputs(r.listing, l);
                if (l != stdout) fclose(l);
            }
        }
    }
    terry_result_free(&r);
    free(source);
    return status;
}
