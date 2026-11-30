#ifndef TERRY_TERRY_H
#define TERRY_TERRY_H

#include <stddef.h>

#include "ternary/ter.h"

typedef struct {
    int line;
    int column;
    char *message;
} terry_diagnostic;

typedef struct {
    tc_program program;
    terry_diagnostic *diagnostics;
    size_t diagnostic_count;
    char *listing;
} terry_result;

int terry_assemble(const char *source, size_t length, terry_result *result);
void terry_result_free(terry_result *result);

#endif
