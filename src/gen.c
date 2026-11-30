#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "ternary/disasm.h"
#include "ternary/machine.h"
#include "ternary/trit.h"

#define ROW_G 6
#define ROW_H 7
#define ROW_I 8
#define MAX_ITERATIONS 64
#define MAX_CONSTANT_DEPTH 1024

typedef enum { IMM_NONE, IMM_FIXED, IMM_EXPR, IMM_LABEL, IMM_BR3 } imm_kind;

typedef struct {
    int op, a, b;
    imm_kind kind;
    int64_t fixed;
    expr *value;
    int value_width;
    int labels[3];
    int long_form, stubs, stub_long[3];
    int line, column;
    int64_t address, imm;
} item;

typedef struct {
    char name[64];
    int index;
    int line, column;
} label;

typedef struct {
    unit *u;
    terry_result *result;
    item *items;
    int count, capacity;
    label *labels;
    int label_count, label_capacity;
    int halt_label;
    int line, column;
    int layout_ready;
    int64_t code_end, data_end;
    int errors_before;
    int quiet;
} gen;

static int reg(int row, int view) { return (row - 4) + 9 * view; }
static int view_of(int field) { return (field + 4) / 9; }
static int row_of(int field) { return (field + 4) % 9; }
static int view_for(int width) { return width == 81 ? 4 : width / 9; }
static int acc(int width) { return width == 81 ? reg(ROW_G, 4) : reg(ROW_H, view_for(width)); }
static int tmp(int width) { return reg(ROW_I, view_for(width)); }

static void error_at(gen *g, int line, int column, const char *message) {
    if (!g->quiet) diag(g->result, line, column, "%s", message);
}

static int new_label(gen *g, const char *name) {
    if (g->label_count == g->label_capacity)
        g->labels = realloc(g->labels, sizeof *g->labels * (size_t)(g->label_capacity = g->label_capacity * 2 + 16));
    label *l = &g->labels[g->label_count];
    memset(l, 0, sizeof *l);
    snprintf(l->name, sizeof l->name, "%s", name ? name : "");
    l->index = -1;
    return g->label_count++;
}

static int find_label(gen *g, const char *name) {
    for (int i = 0; i < g->label_count; i++)
        if (g->labels[i].name[0] && strcmp(g->labels[i].name, name) == 0) return i;
    return -1;
}

static void place(gen *g, int label_index) { g->labels[label_index].index = g->count; }

static item *emit(gen *g, int op, int a, int b) {
    if (g->count == g->capacity) g->items = realloc(g->items, sizeof *g->items * (size_t)(g->capacity = g->capacity * 2 + 64));
    item *it = &g->items[g->count++];
    memset(it, 0, sizeof *it);
    it->op = op;
    it->a = a;
    it->b = b;
    it->line = g->line;
    it->column = g->column;
    return it;
}

static void emit_fixed(gen *g, int op, int a, int b, int64_t value) {
    item *it = emit(g, op, a, b);
    it->kind = IMM_FIXED;
    it->fixed = value;
}

static void emit_jump(gen *g, int op, int a, int label_index) {
    item *it = emit(g, op, a, 0);
    it->kind = IMM_LABEL;
    it->labels[0] = label_index;
}

static void emit_br3(gen *g, int minus, int zero, int plus) {
    item *it = emit(g, TC_OP_BR3, 0, 0);
    it->kind = IMM_BR3;
    it->labels[0] = minus;
    it->labels[1] = zero;
    it->labels[2] = plus;
}

static void emit_load_value(gen *g, int dest, expr *value, int width) {
    item *it = emit(g, TC_OP_LDI, dest, 0);
    it->kind = IMM_EXPR;
    it->value = value;
    it->value_width = width;
}

static decl *find_decl(gen *g, const char *name) {
    for (int i = 0; i < g->u->decl_count; i++)
        if (strcmp(g->u->decls[i].name, name) == 0) return &g->u->decls[i];
    return 0;
}

static tc_big tritwise_const(const char *op, tc_big x, tc_big y, int n) {
    int8_t dx[81], dy[81], dz[81];
    tc_big_to_digits(x, dx, n);
    tc_big_to_digits(y, dy, n);
    for (int i = 0; i < n; i++) {
        int a = dx[i], b = dy[i], s = a + b;
        if (strcmp(op, "&") == 0) dz[i] = (int8_t)(a < b ? a : b);
        else if (strcmp(op, "|") == 0) dz[i] = (int8_t)(a > b ? a : b);
        else if (strcmp(op, "~&") == 0) dz[i] = (int8_t)-(a < b ? a : b);
        else if (strcmp(op, "~|") == 0) dz[i] = (int8_t)-(a > b ? a : b);
        else if (strcmp(op, "^") == 0) dz[i] = (int8_t)-(a * b);
        else if (strcmp(op, "**") == 0) dz[i] = (int8_t)((s > 0) - (s < 0));
        else if (strcmp(op, "/%") == 0) dz[i] = (int8_t)(a == b ? a : 0);
        else dz[i] = (int8_t)(s == 2 ? -1 : s == -2 ? 1 : s);
    }
    return tc_big_from_digits(dz, n);
}

static tc_big monadic_const(const char *op, tc_big x, int n) {
    if (strcmp(op, "-") == 0 || strcmp(op, "~") == 0) return tc_big_wrap(tc_big_neg(x), n);
    if (strcmp(op, "+/") == 0) return tc_big_wrap(tc_big_add(x, tc_big_from_i64(1)), n);
    if (strcmp(op, "-/") == 0) return tc_big_wrap(tc_big_sub(x, tc_big_from_i64(1)), n);
    int8_t d[81];
    tc_big_to_digits(x, d, n);
    for (int i = 0; i < n; i++) {
        int a = d[i];
        if (strcmp(op, "%|") == 0) d[i] = (int8_t)(a == 1 ? 1 : -1);
        else if (strcmp(op, "%/") == 0) d[i] = (int8_t)(a == 0 ? 1 : -1);
        else if (strcmp(op, "%-") == 0) d[i] = (int8_t)(a == -1 ? 1 : -1);
        else if (strcmp(op, "/\\") == 0) d[i] = (int8_t)(a > 0 ? a : 0);
        else d[i] = (int8_t)(a < 0 ? a : 0);
    }
    return tc_big_from_digits(d, n);
}

static int eval_const(gen *g, expr *e, int width, tc_big *out, int depth);

static int fold_constant(gen *g, decl *d, const expr *use, tc_big *out, int depth) {
    if (d->folded) {
        *out = d->value;
        return 1;
    }
    if (d->folding) {
        error_at(g, use->line, use->column, "constant definitions refer to each other in a cycle");
        return 0;
    }
    if (depth >= MAX_CONSTANT_DEPTH) {
        error_at(g, use->line, use->column, "constant definitions nest deeper than 1024 levels");
        return 0;
    }
    d->folding = 1;
    int ok = eval_const(g, d->init[0], 81, out, depth + 1);
    d->folding = 0;
    if (ok && g->layout_ready) {
        d->value = *out;
        d->folded = 1;
    }
    return ok;
}

static int eval_const(gen *g, expr *e, int width, tc_big *out, int depth) {
    if (!e) return 0;
    switch (e->kind) {
        case E_NUM:
            *out = e->number;
            return 1;
        case E_NAME: {
            decl *d = find_decl(g, e->name);
            if (!d) {
                error_at(g, e->line, e->column, "unknown name");
                return 0;
            }
            if (!d->is_const) {
                error_at(g, e->line, e->column, "a variable is not a constant");
                return 0;
            }
            return fold_constant(g, d, e, out, depth);
        }
        case E_ADDR: {
            decl *d = find_decl(g, e->name);
            if (!d || d->is_const) {
                error_at(g, e->line, e->column, "'@' needs a variable");
                return 0;
            }
            *out = tc_big_from_i64(g->layout_ready ? d->address : 0);
            return 1;
        }
        case E_UNARY: {
            tc_big x;
            if (!eval_const(g, e->a, width, &x, depth + 1)) return 0;
            *out = monadic_const(e->op, tc_big_wrap(x, width), width);
            return 1;
        }
        case E_BINARY: {
            tc_big x, y;
            if (strcmp(e->op, "<=>") == 0) break;
            if (!eval_const(g, e->a, width, &x, depth + 1) || !eval_const(g, e->b, width, &y, depth + 1)) return 0;
            x = tc_big_wrap(x, width);
            y = tc_big_wrap(y, width);
            const char *op = e->op;
            int logical = op[0] == '=';
            if (logical) op++;
            if (strcmp(op, "+") == 0) *out = tc_big_add(x, y);
            else if (strcmp(op, "-") == 0) *out = tc_big_sub(x, y);
            else if (strcmp(op, "*") == 0) *out = tc_big_mul(x, y);
            else if (strcmp(op, "/") == 0 || strcmp(op, "%") == 0) {
                if (tc_big_is_zero(y)) {
                    error_at(g, e->line, e->column, "division by zero in a constant");
                    return 0;
                }
                tc_big q, r;
                tc_big_divmod(x, y, &q, &r);
                *out = strcmp(op, "/") == 0 ? q : r;
            } else
                *out = tritwise_const(op, x, y, width);
            *out = tc_big_wrap(*out, width);
            if (logical) *out = tc_big_from_i64(tc_big_sign(*out));
            return 1;
        }
        default:
            break;
    }
    error_at(g, e->line, e->column, "expected a constant expression");
    return 0;
}

static int is_const_expr(gen *g, expr *e) {
    if (!e) return 0;
    switch (e->kind) {
        case E_NUM:
        case E_ADDR:
            return 1;
        case E_NAME: {
            decl *d = find_decl(g, e->name);
            return d && d->is_const;
        }
        case E_UNARY:
            return is_const_expr(g, e->a);
        case E_BINARY:
            return strcmp(e->op, "<=>") != 0 && is_const_expr(g, e->a) && is_const_expr(g, e->b);
        default:
            return 0;
    }
}

static int op_for(const char *op) {
    static const struct {
        const char *op;
        int code;
    } table[] = {{"+", TC_OP_ADD},  {"-", TC_OP_SUB},  {"*", TC_OP_MUL},   {"/", TC_OP_DIV},   {"%", TC_OP_MOD},
                 {"&", TC_OP_MIN},  {"|", TC_OP_MAX},  {"~&", TC_OP_NMIN}, {"~|", TC_OP_NMAX}, {"^", TC_OP_XOR},
                 {"**", TC_OP_ANY}, {"/%", TC_OP_CONS}, {"/+", TC_OP_SUM}};
    if (op[0] == '=') op++;
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        if (strcmp(op, table[i].op) == 0) return table[i].code;
    return 0;
}

static int unary_op(const char *op) {
    static const struct {
        const char *op;
        int code;
    } table[] = {{"-", TC_OP_NEG}, {"~", TC_OP_NEG}, {"+/", TC_OP_INC}, {"-/", TC_OP_DEC}, {"%|", TC_OP_IST},
                 {"%/", TC_OP_ISU}, {"%-", TC_OP_ISF}, {"/\\", TC_OP_CLU}, {"\\/", TC_OP_CLD}};
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        if (strcmp(op, table[i].op) == 0) return table[i].code;
    return 0;
}

static void materialize_sign(gen *g, int dest) {
    int minus = new_label(g, 0), zero = new_label(g, 0), plus = new_label(g, 0), end = new_label(g, 0);
    emit_br3(g, minus, zero, plus);
    place(g, minus);
    emit_fixed(g, TC_OP_LDI, dest, 0, -1);
    emit_jump(g, TC_OP_JMP, 0, end);
    place(g, zero);
    emit_fixed(g, TC_OP_LDI, dest, 0, 0);
    emit_jump(g, TC_OP_JMP, 0, end);
    place(g, plus);
    emit_fixed(g, TC_OP_LDI, dest, 0, 1);
    place(g, end);
}

static int gen_expr(gen *g, expr *e, int width);

static int var_view(decl *d, int width) { return view_for(d->width < width ? d->width : width); }

static int gen_address(gen *g, expr *e) { return gen_expr(g, e, 27); }

static void scale_index(gen *g, int elem_trytes) {
    if (elem_trytes == 1) return;
    emit_fixed(g, TC_OP_LDI, reg(ROW_I, 3), 0, elem_trytes);
    emit(g, TC_OP_MUL, reg(ROW_H, 3), reg(ROW_I, 3));
}

static void emit_mem(gen *g, int op, int a, int base, expr *address_of, int64_t offset) {
    item *it = emit(g, op, a, base);
    if (address_of) {
        it->kind = IMM_EXPR;
        it->value = address_of;
        it->value_width = 27;
    } else {
        it->kind = IMM_FIXED;
        it->fixed = offset;
    }
}

static expr *address_expr(expr *named) {
    expr *a = calloc(1, sizeof *a);
    a->kind = E_ADDR;
    a->line = named->line;
    a->column = named->column;
    strcpy(a->name, named->name);
    return a;
}

static int gen_triple(gen *g, expr *e) {
    int r = acc(81);
    if (e->kind == E_BINARY && strcmp(e->op, "<=>") != 0 && e->op[0] != '=') {
        if (e->a->kind != E_REG && e->a->kind != E_NUM && e->a->kind != E_NAME) {
            error_at(g, e->line, e->column, "this expression is too complex for a triple; use registers");
            return 0;
        }
        if (e->b->kind == E_REG) {
            if (!gen_triple(g, e->a)) return 0;
            emit(g, op_for(e->op), r, e->b->reg_field);
            return 1;
        }
        if (!is_const_expr(g, e->b)) {
            error_at(g, e->line, e->column, "in a triple expression the right operand must be a register or a constant");
            return 0;
        }
        int left_row = e->a->kind == E_REG ? row_of(e->a->reg_field) : -1;
        int spill = left_row >= 0 && left_row < 3 ? reg(3, 4) : reg(0, 4);
        emit(g, TC_OP_PUSH, spill, 0);
        emit_load_value(g, spill, e->b, 81);
        if (!gen_triple(g, e->a)) return 0;
        emit(g, op_for(e->op), r, spill);
        emit(g, TC_OP_POP, spill, 0);
        return 1;
    }
    if (e->kind == E_UNARY) {
        if (e->a->kind != E_REG && e->a->kind != E_NUM && e->a->kind != E_NAME) {
            error_at(g, e->line, e->column, "a triple expression may have at most one operator");
            return 0;
        }
        if (!gen_triple(g, e->a)) return 0;
        emit(g, unary_op(e->op), r, 0);
        return 1;
    }
    switch (e->kind) {
        case E_NUM:
            if (!tc_big_in_range(e->number, 27)) {
                error_at(g, e->line, e->column, "triple constants must fit in a word");
                return 0;
            }
            emit_load_value(g, r, e, 81);
            return 1;
        case E_REG:
            emit(g, TC_OP_MOV, r, e->reg_field);
            return 1;
        case E_NAME: {
            decl *d = find_decl(g, e->name);
            if (!d) {
                error_at(g, e->line, e->column, "unknown name");
                return 0;
            }
            if (d->is_const) {
                emit_load_value(g, r, e, 81);
                return 1;
            }
            if (d->width != 81) emit_fixed(g, TC_OP_LDI, r, 0, 0);
            emit_mem(g, TC_OP_LD, d->width == 81 ? r : reg(ROW_G, view_for(d->width)), 0, address_expr(e), 0);
            return 1;
        }
        default:
            error_at(g, e->line, e->column, "this expression is too complex for a triple; use registers");
            return 0;
    }
}

static int is_leaf(gen *g, expr *e) {
    if (e->kind == E_REG || e->kind == E_ADDR || e->kind == E_NUM) return 1;
    if (e->kind == E_NAME) return find_decl(g, e->name) != 0;
    return is_const_expr(g, e);
}

static int leaf_source(gen *g, expr *e, int width) {
    if (e->kind == E_REG) return e->reg_field;
    if (e->kind == E_NAME) {
        decl *d = find_decl(g, e->name);
        if (!d->is_const) {
            int t = reg(ROW_I, var_view(d, width));
            emit_mem(g, TC_OP_LD, t, 0, address_expr(e), 0);
            return t;
        }
    }
    emit_load_value(g, tmp(width), e, width);
    return tmp(width);
}

static int compare_source(gen *g, expr *e, int width) {
    if (e->kind == E_REG && tc_view_trits(view_of(e->reg_field)) > width) {
        emit(g, TC_OP_MOV, tmp(width), e->reg_field);
        return tmp(width);
    }
    return leaf_source(g, e, width);
}

static int gen_condition(gen *g, expr *cond) {
    if (cond->kind == E_BINARY && strcmp(cond->op, "<=>") == 0) {
        int r = acc(27);
        if (is_leaf(g, cond->b)) {
            if (!gen_expr(g, cond->a, 27)) return 0;
            emit(g, TC_OP_CMP, r, compare_source(g, cond->b, 27));
        } else {
            if (!gen_expr(g, cond->b, 27)) return 0;
            emit(g, TC_OP_PUSH, r, 0);
            if (!gen_expr(g, cond->a, 27)) return 0;
            emit(g, TC_OP_POP, tmp(27), 0);
            emit(g, TC_OP_CMP, r, tmp(27));
        }
        return 1;
    }
    return gen_expr(g, cond, 27);
}

static int sign_target(expr *q, int sign_index) {
    for (int i = 0; i < q->outcome_count; i++)
        if (q->outcomes[i].signs[sign_index]) return i;
    return 0;
}

static int gen_quaternary(gen *g, expr *e, int width) {
    if (!gen_condition(g, e->a)) return 0;
    int blocks[3] = {0, 0, 0}, end = new_label(g, 0);
    for (int i = 0; i < e->outcome_count; i++) blocks[i] = new_label(g, 0);
    emit_br3(g, blocks[sign_target(e, 0)], blocks[sign_target(e, 1)], blocks[sign_target(e, 2)]);
    for (int i = 0; i < e->outcome_count; i++) {
        place(g, blocks[i]);
        if (!e->outcomes[i].value) {
            error_at(g, e->outcomes[i].line, e->outcomes[i].column, "a label can only be an outcome of goto");
            return 0;
        }
        if (!(width == 81 ? gen_triple(g, e->outcomes[i].value) : gen_expr(g, e->outcomes[i].value, width))) return 0;
        if (i + 1 < e->outcome_count) emit_jump(g, TC_OP_JMP, 0, end);
    }
    place(g, end);
    return 1;
}

static int gen_expr(gen *g, expr *e, int width) {
    if (!e) return 0;
    if (e->kind == E_QUAT) return gen_quaternary(g, e, width);
    if (width == 81) return gen_triple(g, e);
    int r = acc(width);
    if (is_const_expr(g, e)) {
        emit_load_value(g, r, e, width);
        return 1;
    }
    switch (e->kind) {
        case E_REG:
            emit(g, TC_OP_MOV, r, e->reg_field);
            return 1;
        case E_NAME: {
            decl *d = find_decl(g, e->name);
            if (!d) {
                error_at(g, e->line, e->column, "unknown name");
                return 0;
            }
            int t = reg(ROW_I, var_view(d, width));
            emit_mem(g, TC_OP_LD, t, 0, address_expr(e), 0);
            emit(g, TC_OP_MOV, r, t);
            return 1;
        }
        case E_INDEX: {
            decl *d = find_decl(g, e->name);
            if (!d || d->is_const) {
                error_at(g, e->line, e->column, "unknown array");
                return 0;
            }
            if (!gen_address(g, e->a)) return 0;
            scale_index(g, d->width / 9);
            int t = reg(ROW_I, var_view(d, width));
            emit_mem(g, TC_OP_LD, t, reg(ROW_H, 3), address_expr(e), 0);
            emit(g, TC_OP_MOV, r, t);
            return 1;
        }
        case E_MEM: {
            if (!gen_address(g, e->a)) return 0;
            int view = view_for(e->width < width ? e->width : width);
            emit_mem(g, TC_OP_LD, reg(ROW_I, view), reg(ROW_H, 3), 0, 0);
            emit(g, TC_OP_MOV, r, reg(ROW_I, view));
            return 1;
        }
        case E_UNARY:
            if (!gen_expr(g, e->a, width)) return 0;
            emit(g, unary_op(e->op), r, 0);
            return 1;
        case E_BINARY: {
            int compare = strcmp(e->op, "<=>") == 0;
            int op = compare ? TC_OP_CMP : op_for(e->op);
            if (is_leaf(g, e->b)) {
                if (!gen_expr(g, e->a, width)) return 0;
                emit(g, op, r, compare ? compare_source(g, e->b, width) : leaf_source(g, e->b, width));
            } else {
                if (!gen_expr(g, e->b, width)) return 0;
                emit(g, TC_OP_PUSH, r, 0);
                if (!gen_expr(g, e->a, width)) return 0;
                emit(g, TC_OP_POP, tmp(width), 0);
                emit(g, op, r, tmp(width));
            }
            if (compare || e->op[0] == '=') materialize_sign(g, r);
            return 1;
        }
        default:
            error_at(g, e->line, e->column, "unsupported expression");
            return 0;
    }
}

static int width_of_target(gen *g, expr *t, decl **out) {
    *out = 0;
    switch (t->kind) {
        case E_REG:
            return tc_view_trits(view_of(t->reg_field));
        case E_NAME:
        case E_INDEX:
            *out = find_decl(g, t->name);
            if (!*out) {
                error_at(g, t->line, t->column, "unknown name");
                return 0;
            }
            if ((*out)->is_const) {
                error_at(g, t->line, t->column, "a constant cannot be assigned to");
                return 0;
            }
            return (*out)->width;
        case E_MEM:
            return t->width;
        default:
            error_at(g, t->line, t->column, "this cannot be assigned to");
            return 0;
    }
}

static void gen_assign(gen *g, stmt *s) {
    expr *value = s->value;
    if (strcmp(s->op, "=") != 0) {
        expr *b = calloc(1, sizeof *b);
        b->kind = E_BINARY;
        b->line = s->line;
        b->column = s->column;
        snprintf(b->op, sizeof b->op, "%.*s", (int)strlen(s->op) - 1, s->op);
        b->a = s->target;
        b->b = value;
        value = b;
    }
    decl *d;
    int width = width_of_target(g, s->target, &d);
    if (!width) return;
    expr *t = s->target;
    if (t->kind == E_REG) {
        if (value->kind == E_NUM && !(width == 81 && !tc_big_in_range(value->number, 27))) {
            emit_load_value(g, t->reg_field, value, width);
            return;
        }
        if (value->kind == E_REG) {
            emit(g, TC_OP_MOV, t->reg_field, value->reg_field);
            return;
        }
        if (gen_expr(g, value, width)) emit(g, TC_OP_MOV, t->reg_field, acc(width));
        return;
    }
    if (t->kind == E_NAME) {
        if (gen_expr(g, value, width)) emit_mem(g, TC_OP_ST, acc(width), 0, address_expr(t), 0);
        return;
    }
    if (width == 81) {
        if (value->kind != E_REG || view_of(value->reg_field) != 4 || row_of(value->reg_field) == ROW_G) {
            error_at(g, value->line, value->column, "triple array elements and memory take a 9a or 9b register");
            return;
        }
        if (!gen_address(g, t->kind == E_INDEX ? t->a : t->a)) return;
        if (t->kind == E_INDEX) scale_index(g, 9);
        emit_mem(g, TC_OP_ST, value->reg_field, reg(ROW_H, 3), t->kind == E_INDEX ? address_expr(t) : 0, 0);
        return;
    }
    if (!gen_expr(g, value, width)) return;
    emit(g, TC_OP_PUSH, acc(width), 0);
    if (!gen_address(g, t->a)) return;
    if (t->kind == E_INDEX) scale_index(g, d->width / 9);
    emit(g, TC_OP_POP, tmp(width), 0);
    emit_mem(g, TC_OP_ST, tmp(width), reg(ROW_H, 3), t->kind == E_INDEX ? address_expr(t) : 0, 0);
}

static int label_ref(gen *g, const char *name, int line, int column, int continue_label) {
    if (strcmp(name, "End") == 0) return g->halt_label;
    if (strcmp(name, "Continue") == 0) {
        if (continue_label < 0) {
            error_at(g, line, column, "Continue is only meaningful as a goto outcome");
            return g->halt_label;
        }
        return continue_label;
    }
    int l = find_label(g, name);
    if (l < 0) {
        error_at(g, line, column, "unknown label");
        return g->halt_label;
    }
    return l;
}

static void gen_goto(gen *g, stmt *s) {
    if (!s->value) {
        emit_jump(g, TC_OP_JMP, 0, label_ref(g, s->label, s->line, s->column, -1));
        return;
    }
    expr *q = s->value;
    if (!gen_condition(g, q->a)) return;
    int after = new_label(g, 0), targets[3];
    for (int i = 0; i < q->outcome_count; i++) {
        if (!q->outcomes[i].label[0]) {
            error_at(g, q->outcomes[i].line, q->outcomes[i].column, "goto outcomes must be labels");
            return;
        }
        targets[i] = label_ref(g, q->outcomes[i].label, q->outcomes[i].line, q->outcomes[i].column, after);
    }
    emit_br3(g, targets[sign_target(q, 0)], targets[sign_target(q, 1)], targets[sign_target(q, 2)]);
    place(g, after);
}

static void gen_instruction(gen *g, stmt *s) {
    operand *o = s->operands;
    int op = s->info->opcode;
    switch (s->info->format) {
        case TC_FMT_N:
            emit(g, op, 0, 0);
            break;
        case TC_FMT_R:
            if (op == TC_OP_JR && view_of(o[0].reg_field) != 3) {
                error_at(g, s->line, s->column, "JR needs a word register");
                return;
            }
            emit(g, op, o[0].reg_field, 0);
            break;
        case TC_FMT_RR:
            emit(g, op, o[0].reg_field, o[1].reg_field);
            break;
        case TC_FMT_RI:
        case TC_FMT_RS: {
            item *it = emit(g, op, o[0].reg_field, 0);
            it->kind = IMM_EXPR;
            it->value = o[1].value;
            it->value_width = op == TC_OP_LDI ? tc_view_trits(view_of(o[0].reg_field)) : 27;
            break;
        }
        case TC_FMT_M: {
            item *it = emit(g, op, o[0].reg_field, o[1].base_field);
            if (o[1].value) {
                it->kind = IMM_EXPR;
                it->value = o[1].value;
                it->value_width = 27;
            } else {
                it->kind = IMM_FIXED;
            }
            break;
        }
        case TC_FMT_J:
            emit_jump(g, op, 0, label_ref(g, o[0].label, s->line, s->column, -1));
            break;
        case TC_FMT_BT:
            emit_jump(g, op, o[0].relation_value + 3 * o[0].relation_polarity, label_ref(g, o[1].label, s->line, s->column, -1));
            break;
        case TC_FMT_B3:
            emit_br3(g, label_ref(g, o[0].label, s->line, s->column, -1), label_ref(g, o[1].label, s->line, s->column, -1),
                     label_ref(g, o[2].label, s->line, s->column, -1));
            break;
        case TC_FMT_S: {
            item *it = emit(g, op, 0, 0);
            it->kind = IMM_EXPR;
            it->value = o[0].value;
            it->value_width = 27;
            break;
        }
    }
}

static void lower(gen *g) {
    for (int i = 0; i < g->u->stmt_count; i++) {
        stmt *s = &g->u->stmts[i];
        if (s->kind != S_LABEL) continue;
        if (find_label(g, s->label) >= 0) {
            error_at(g, s->line, s->column, "duplicated label");
            continue;
        }
        new_label(g, s->label);
    }
    g->halt_label = new_label(g, 0);
    for (int i = 0; i < g->u->stmt_count; i++) {
        stmt *s = &g->u->stmts[i];
        g->line = s->line;
        g->column = s->column;
        switch (s->kind) {
            case S_LABEL: {
                int l = find_label(g, s->label);
                if (l >= 0 && g->labels[l].index < 0) place(g, l);
                break;
            }
            case S_ASSIGN:
                gen_assign(g, s);
                break;
            case S_CALL: {
                tc_big service;
                if (!is_const_expr(g, s->value)) {
                    error_at(g, s->line, s->column, "call needs a constant service number");
                    break;
                }
                if (!eval_const(g, s->value, 27, &service, 0)) break;
                if (!tc_big_in_range(service, 27)) {
                    error_at(g, s->value->line, s->value->column, "a service number must fit in a word");
                    break;
                }
                emit_fixed(g, TC_OP_SYS, 0, 0, tc_big_to_i64(service));
                break;
            }
            case S_GOTO:
                gen_goto(g, s);
                break;
            case S_GOSUB:
                emit_jump(g, TC_OP_JSR, 0, label_ref(g, s->label, s->line, s->column, -1));
                break;
            case S_RETURN:
                emit(g, TC_OP_RET, 0, 0);
                break;
            case S_PUSH:
                emit(g, TC_OP_PUSH, s->reg_field, 0);
                break;
            case S_POP:
                emit(g, TC_OP_POP, s->reg_field, 0);
                break;
            case S_INSTR:
                gen_instruction(g, s);
                break;
        }
    }
    g->line = 0;
    g->column = 0;
    place(g, g->halt_label);
    emit(g, TC_OP_HALT, 0, 0);
}

static int64_t label_address(gen *g, int l) {
    int index = g->labels[l].index;
    return index < g->count ? g->items[index].address : g->code_end;
}

static int fits(int64_t v, int trits) { return v >= -(tc_pow3(trits) - 1) / 2 && v <= (tc_pow3(trits) - 1) / 2; }

static int item_size(const item *it) {
    if (it->kind == IMM_BR3) {
        if (!it->stubs) return 6;
        int size = 6;
        for (int k = 0; k < 3; k++) size += it->stub_long[k] ? 6 : 3;
        return size;
    }
    return it->long_form ? 6 : 3;
}

static int resolve(gen *g, int final) {
    int changed = 0;
    for (int i = 0; i < g->count; i++) {
        item *it = &g->items[i];
        int64_t next = it->address + (it->kind == IMM_BR3 ? 6 : (it->long_form ? 6 : 3));
        switch (it->kind) {
            case IMM_NONE:
                it->imm = 0;
                break;
            case IMM_FIXED:
                it->imm = it->fixed;
                break;
            case IMM_EXPR: {
                tc_big v;
                int before = (int)g->result->diagnostic_count;
                if (!eval_const(g, it->value, it->value_width, &v, 0) || !tc_big_fits_i64(v) || !tc_big_in_range(v, 27)) {
                    if ((int)g->result->diagnostic_count == before)
                        error_at(g, it->value->line, it->value->column, "value does not fit in a word");
                    return -1;
                }
                if (final && !tc_big_in_range(v, it->value_width > 27 ? 27 : it->value_width))
                    error_at(g, it->value->line, it->value->column, "value does not fit in the destination");
                it->imm = tc_big_to_i64(v);
                break;
            }
            case IMM_LABEL:
                it->imm = label_address(g, it->labels[0]) - next;
                break;
            case IMM_BR3: {
                int64_t off[3];
                for (int k = 0; k < 3; k++) off[k] = label_address(g, it->labels[k]) - next;
                if (!it->stubs && (!fits(off[0], 9) || !fits(off[1], 9) || !fits(off[2], 9))) {
                    it->stubs = 1;
                    changed = 1;
                }
                if (it->stubs) {
                    int64_t at = next;
                    for (int k = 0; k < 3; k++) {
                        int64_t stub_next = at + (it->stub_long[k] ? 6 : 3);
                        int64_t target = label_address(g, it->labels[k]) - stub_next;
                        if (!it->stub_long[k] && !fits(target, 14)) {
                            it->stub_long[k] = 1;
                            changed = 1;
                        }
                        off[k] = at - next;
                        at = stub_next;
                    }
                }
                it->imm = off[0] + off[1] * tc_pow3(9) + off[2] * tc_pow3(18);
                break;
            }
        }
        if (it->kind != IMM_BR3 && it->kind != IMM_NONE && !it->long_form && !fits(it->imm, 14)) {
            it->long_form = 1;
            changed = 1;
        }
    }
    return changed;
}

static int64_t decl_trytes(const decl *d) { return d->count * (d->width / 9); }

static void layout(gen *g) {
    int64_t address = 0;
    for (int i = 0; i < g->count; i++) {
        g->items[i].address = address;
        address += item_size(&g->items[i]);
    }
    g->code_end = address;
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        if (d->is_const) continue;
        d->address = address;
        address += decl_trytes(d);
    }
    g->data_end = address;
    g->layout_ready = 1;
    for (int i = 0; i < g->u->decl_count; i++) g->u->decls[i].folded = 0;
    g->quiet = 1;
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        tc_big value;
        if (d->is_const) fold_constant(g, d, d->init[0], &value, 0);
    }
    g->quiet = 0;
}

static int fits_memory(gen *g) {
    if (g->data_end <= TC_DEFAULT_MEMORY) return 1;
    int line = 1, column = 1;
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        if (!d->is_const && d->address + decl_trytes(d) > TC_DEFAULT_MEMORY) {
            line = d->line;
            column = d->column;
            break;
        }
    }
    diag(g->result, line, column, "the program does not fit in %lld trytes of memory", (long long)TC_DEFAULT_MEMORY);
    return 0;
}

static int64_t encode(int op, int a, int b, int long_form, int64_t short_imm) {
    return op + tc_pow3(4) * a + tc_pow3(8) * b + tc_pow3(12) * long_form + tc_pow3(13) * short_imm;
}

static void put_word(int16_t *mem, int64_t address, int64_t word) {
    for (int k = 0; k < 3; k++) {
        int64_t t = tc_wrap(word, 9);
        mem[address + k] = (int16_t)t;
        word = (word - t) / tc_pow3(9);
    }
}

static void put_big(int16_t *mem, int64_t address, int trytes, tc_big value) {
    for (int k = 0; k < trytes; k++) {
        tc_big t = tc_big_wrap(value, 9);
        mem[address + k] = (int16_t)tc_big_to_i64(t);
        tc_big_divmod(tc_big_sub(value, t), tc_big_pow3(9), &value, 0);
    }
}

static void emit_item(gen *g, const item *it, int16_t *mem) {
    int64_t at = it->address;
    if (it->kind == IMM_BR3) {
        put_word(mem, at, encode(it->op, 0, 0, 1, 0));
        put_word(mem, at + 3, it->imm);
        if (!it->stubs) return;
        at += 6;
        for (int k = 0; k < 3; k++) {
            int64_t next = at + (it->stub_long[k] ? 6 : 3);
            int64_t off = label_address(g, it->labels[k]) - next;
            if (it->stub_long[k]) {
                put_word(mem, at, encode(TC_OP_JMP, 0, 0, 1, 0));
                put_word(mem, at + 3, off);
            } else {
                put_word(mem, at, encode(TC_OP_JMP, 0, 0, 0, off));
            }
            at = next;
        }
        return;
    }
    if (it->long_form) {
        put_word(mem, at, encode(it->op, it->a, it->b, 1, 0));
        put_word(mem, at + 3, it->imm);
    } else {
        put_word(mem, at, encode(it->op, it->a, it->b, 0, it->imm));
    }
}

typedef struct {
    char *data;
    size_t length, capacity;
} text;

static void append(text *t, const char *fmt, ...) {
    va_list args;
    for (;;) {
        va_start(args, fmt);
        int n = vsnprintf(t->data ? t->data + t->length : 0, t->data ? t->capacity - t->length : 0, fmt, args);
        va_end(args);
        if (t->data && t->length + (size_t)n < t->capacity) {
            t->length += (size_t)n;
            return;
        }
        t->capacity = (t->capacity + (size_t)n + 1) * 2;
        t->data = realloc(t->data, t->capacity);
    }
}

static void hept_word(int64_t word, char *out) {
    static const char HEPT[] = "0123456789ABCDEFGHKMNPRTVXZ";
    for (int j = 8; j >= 0; j--) {
        int v = tc_digit(word, 3 * j) + 3 * tc_digit(word, 3 * j + 1) + 9 * tc_digit(word, 3 * j + 2) + 13;
        *out++ = HEPT[v];
    }
    *out = 0;
}

typedef struct {
    const char *src, *at;
    int line;
} source_cursor;

static const char *line_text(source_cursor *c, int line, int *length) {
    if (line < c->line) {
        c->at = c->src;
        c->line = 1;
    }
    for (; c->line < line && *c->at; c->line++) {
        while (*c->at && *c->at != '\n') c->at++;
        if (*c->at) c->at++;
    }
    const char *end = c->at;
    while (*end && *end != '\n' && *end != '\r') end++;
    *length = (int)(end - c->at);
    return c->at;
}

static int64_t word_at(const int16_t *mem, int64_t a) { return mem[a] + mem[a + 1] * tc_pow3(9) + mem[a + 2] * tc_pow3(18); }

static void build_listing(gen *g, const char *src, const int16_t *mem) {
    text t = {0};
    source_cursor cursor = {src, src, 1};
    int last_line = -1, next_item = 0;
    for (int64_t a = 0; a < g->code_end;) {
        int line = 0;
        while (next_item < g->count && g->items[next_item].address < a) next_item++;
        for (int i = next_item; i < g->count && g->items[i].address == a; i++) line = g->items[i].line;
        int64_t w = word_at(mem, a);
        int has_next = a + 6 <= g->data_end;
        char dis[160], hw[16], hi[16] = "";
        int words = tc_disassemble(w, has_next ? word_at(mem, a + 3) : 0, has_next, dis, sizeof dis);
        hept_word(w, hw);
        if (words == 2) hept_word(word_at(mem, a + 3), hi);
        append(&t, "%8lld  %s %-9s  %-32s", (long long)a, hw, hi, dis);
        if (line && line != last_line) {
            int n;
            const char *s = line_text(&cursor, line, &n);
            append(&t, "  | %4d  %.*s", line, n, s);
            last_line = line;
        }
        append(&t, "\n");
        a += 3 * words;
    }
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        if (!d->is_const) append(&t, "%8lld  %s (%lld trytes)\n", (long long)d->address, d->name, (long long)decl_trytes(d));
    }
    g->result->listing = t.data;
}

static void json_string(text *t, const char *s) {
    append(t, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') append(t, "\\%c", *s);
        else append(t, "%c", *s);
    }
    append(t, "\"");
}

static void add_segment(tc_program *p, tc_segment s) {
    p->segments = realloc(p->segments, sizeof *p->segments * (p->count + 1));
    p->segments[p->count++] = s;
}

static int fill_data(gen *g, int16_t *mem) {
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        if (d->is_const) continue;
        int k = d->width / 9;
        if (d->string) {
            for (int j = 0; j < d->string_length; j++) {
                if (k == 1 && d->string[j] > TC_TRYTE_HALF) {
                    error_at(g, d->line, d->column, "a character does not fit in a tryte");
                    return 0;
                }
                put_big(mem, d->address + j * k, k, tc_big_from_i64(d->string[j]));
            }
            continue;
        }
        int values = d->count == 1 && d->init_count >= 1 ? 1 : d->init_count;
        for (int j = 0; j < values && j < d->count; j++) {
            tc_big v;
            if (!eval_const(g, d->init[j], d->width, &v, 0)) return 0;
            if (!tc_big_in_range(v, d->width)) {
                error_at(g, d->init[j]->line, d->init[j]->column, "value does not fit in the variable");
                return 0;
            }
            put_big(mem, d->address + j * k, k, v);
        }
    }
    return 1;
}

static int size_arrays(gen *g) {
    for (int i = 0; i < g->u->decl_count; i++) {
        decl *d = &g->u->decls[i];
        for (int j = 0; j < i; j++)
            if (strcmp(g->u->decls[j].name, d->name) == 0) error_at(g, d->line, d->column, "duplicated name");
        if (d->count != -1) continue;
        tc_big n;
        expr *count = d->init[d->init_count];
        if (!eval_const(g, count, 27, &n, 0)) return 0;
        if (tc_big_sign(n) <= 0 || !tc_big_fits_i64(n) || tc_big_to_i64(n) > TC_DEFAULT_MEMORY) {
            error_at(g, count->line, count->column, "an array length must be positive");
            return 0;
        }
        d->count = tc_big_to_i64(n);
        if (d->init_count > d->count || d->string_length > d->count) {
            error_at(g, d->line, d->column, "more initial values than elements");
            return 0;
        }
    }
    return 1;
}

int generate(unit *u, const char *src, terry_result *result) {
    gen g;
    memset(&g, 0, sizeof g);
    g.u = u;
    g.result = result;
    size_t errors = result->diagnostic_count;
    if (!size_arrays(&g)) return 0;
    lower(&g);
    if (result->diagnostic_count > errors) return 0;
    int converged = 0;
    for (int iteration = 0; iteration < MAX_ITERATIONS; iteration++) {
        layout(&g);
        if (!fits_memory(&g)) return 0;
        int changed = resolve(&g, 0);
        if (changed < 0) return 0;
        if (!changed) {
            converged = 1;
            break;
        }
    }
    if (!converged) {
        diag(result, 1, 1, "the program layout did not settle");
        return 0;
    }
    resolve(&g, 1);
    if (result->diagnostic_count > errors) return 0;
    int16_t *mem = calloc((size_t)(g.data_end ? g.data_end : 1), sizeof *mem);
    if (!mem) {
        diag(result, 1, 1, "out of memory");
        return 0;
    }
    for (int i = 0; i < g.count; i++) emit_item(&g, &g.items[i], mem);
    if (!fill_data(&g, mem)) return 0;
    tc_program *p = &result->program;
    p->format_major = TC_TER_FORMAT_MAJOR;
    p->isa_major = TC_ISA_MAJOR;
    p->entry = 0;
    add_segment(p, (tc_segment){TC_SEG_LOAD, 0, g.data_end, mem, 0, 0});
    text sym = {0};
    append(&sym, "{\"labels\":{");
    int first = 1;
    for (int i = 0; i < g.label_count; i++)
        if (g.labels[i].name[0]) {
            append(&sym, first ? "" : ",");
            json_string(&sym, g.labels[i].name);
            append(&sym, ":%lld", (long long)label_address(&g, i));
            first = 0;
        }
    append(&sym, "},\"variables\":{");
    first = 1;
    for (int i = 0; i < u->decl_count; i++) {
        decl *d = &u->decls[i];
        if (d->is_const) continue;
        append(&sym, first ? "" : ",");
        json_string(&sym, d->name);
        append(&sym, ":{\"address\":%lld,\"width\":%d,\"count\":%lld}", (long long)d->address, d->width, (long long)d->count);
        first = 0;
    }
    append(&sym, "}}");
    add_segment(p, (tc_segment){TC_SEG_SYMBOLS, 0, 0, 0, sym.data, sym.length});
    text map = {0};
    append(&map, "[");
    for (int i = 0; i < g.count; i++)
        append(&map, "%s[%lld,%d,%d]", i ? "," : "", (long long)g.items[i].address, g.items[i].line, g.items[i].column);
    append(&map, "]");
    add_segment(p, (tc_segment){TC_SEG_SOURCE_MAP, 0, 0, 0, map.data, map.length});
    build_listing(&g, src, mem);
    free(g.items);
    free(g.labels);
    return 1;
}
