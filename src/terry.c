#include <stdlib.h>
#include <string.h>

#include "internal.h"

static void free_expr(expr *e) {
    if (!e) return;
    free_expr(e->a);
    free_expr(e->b);
    for (int i = 0; i < e->outcome_count; i++) free_expr(e->outcomes[i].value);
    free(e);
}

static void free_unit(unit *u) {
    for (int i = 0; i < u->decl_count; i++) {
        for (int j = 0; j <= u->decls[i].init_count; j++)
            if (u->decls[i].init && (j < u->decls[i].init_count || u->decls[i].count == -1)) free_expr(u->decls[i].init[j]);
        free(u->decls[i].init);
        free(u->decls[i].string);
    }
    free(u->decls);
    free(u->stmts);
}

static int compare(const void *a, const void *b) {
    const terry_diagnostic *x = a, *y = b;
    return x->line != y->line ? x->line - y->line : x->column - y->column;
}

int terry_assemble(const char *source, size_t length, terry_result *result) {
    memset(result, 0, sizeof *result);
    char *src = malloc(length + 1);
    memcpy(src, source, length);
    src[length] = 0;
    unit u;
    parse_unit(src, length, &u, result);
    int ok = result->diagnostic_count == 0 && generate(&u, src, result);
    if (!ok) {
        tc_program_free(&result->program);
        free(result->listing);
        result->listing = 0;
    }
    qsort(result->diagnostics, result->diagnostic_count, sizeof *result->diagnostics, compare);
    free_unit(&u);
    free(src);
    return ok;
}

void terry_result_free(terry_result *result) {
    tc_program_free(&result->program);
    for (size_t i = 0; i < result->diagnostic_count; i++) free(result->diagnostics[i].message);
    free(result->diagnostics);
    free(result->listing);
    memset(result, 0, sizeof *result);
}
