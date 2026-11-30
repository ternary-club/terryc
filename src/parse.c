#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "ternary/machine.h"

#define MAX_NESTING 256

typedef struct {
    lexer lx;
    token cur;
    terry_result *result;
    unit *u;
    int internal;
    int failed;
    int nesting;
} parser;

static void next(parser *p) {
    free(p->cur.string);
    p->cur = lexer_next(&p->lx);
}

static token peek_token(parser *p, int skip_newlines) {
    if (skip_newlines && p->cur.kind != T_NEWLINE) return p->cur;
    lexer copy = p->lx;
    terry_result scratch = {0};
    copy.result = &scratch;
    token t;
    do {
        t = lexer_next(&copy);
        free(t.string);
        t.string = 0;
    } while (skip_newlines && t.kind == T_NEWLINE);
    for (size_t i = 0; i < scratch.diagnostic_count; i++) free(scratch.diagnostics[i].message);
    free(scratch.diagnostics);
    return t;
}

static int is_op(parser *p, const char *op) { return p->cur.kind == T_OP && strcmp(p->cur.text, op) == 0; }
static int is_punct(parser *p, char c) { return p->cur.kind == T_PUNCT && p->cur.text[0] == c; }
static int is_word(parser *p, const char *w) { return p->cur.kind == T_NAME && strcmp(p->cur.text, w) == 0; }

static void error(parser *p, const char *message) {
    if (!p->failed) diag(p->result, p->cur.line, p->cur.column, "%s", message);
    p->failed = 1;
}

static int expect_punct(parser *p, char c, const char *message) {
    if (!is_punct(p, c)) {
        error(p, message);
        return 0;
    }
    next(p);
    return 1;
}

static expr *new_expr(parser *p, expr_kind kind) {
    expr *e = calloc(1, sizeof *e);
    e->kind = kind;
    e->line = p->cur.line;
    e->column = p->cur.column;
    e->height = 1;
    return e;
}

static int height(const expr *e) { return e ? e->height : 0; }

static expr *nest(parser *p, expr *e, const expr *child) {
    if (e && height(child) + 1 > e->height) e->height = height(child) + 1;
    if (e && e->height > MAX_NESTING) error(p, "this expression nests deeper than 256 levels");
    return e;
}

static const char *const KEYWORDS[] = {"tryte", "word", "triple", "const", "store", "load",
                                       "call",  "goto", "gosub",  "return", "push", "pop", 0};

static int is_keyword(const char *w) {
    for (int i = 0; KEYWORDS[i]; i++)
        if (strcmp(KEYWORDS[i], w) == 0) return 1;
    return 0;
}

static int size_width(const char *w) {
    return strcmp(w, "tryte") == 0 ? 9 : strcmp(w, "word") == 0 ? 27 : strcmp(w, "triple") == 0 ? 81 : 0;
}

static expr *parse_expr(parser *p, int allow_labels);

static expr *parse_memory(parser *p, int width) {
    expr *e = new_expr(p, E_MEM);
    e->width = width;
    next(p);
    e->a = parse_expr(p, 0);
    nest(p, e, e->a);
    expect_punct(p, ']', "expected ']'");
    return e;
}

static expr *parse_primary(parser *p) {
    if (p->failed) return 0;
    token t = p->cur;
    if (t.kind == T_BAD) {
        p->failed = 1;
        return 0;
    }
    if (t.kind == T_NUMBER) {
        expr *e = new_expr(p, E_NUM);
        e->number = t.number;
        next(p);
        return e;
    }
    if (t.kind == T_REG) {
        expr *e = new_expr(p, E_REG);
        e->reg_field = t.reg_field;
        strcpy(e->name, t.text);
        next(p);
        return e;
    }
    if (is_punct(p, '(')) {
        next(p);
        expr *e = parse_expr(p, 0);
        expect_punct(p, ')', "expected ')'");
        return e;
    }
    if (is_punct(p, '[')) return parse_memory(p, 9);
    if (is_punct(p, '@')) {
        next(p);
        if (p->cur.kind != T_NAME) {
            error(p, "expected a variable name after '@'");
            return 0;
        }
        expr *e = new_expr(p, E_ADDR);
        strcpy(e->name, p->cur.text);
        next(p);
        return e;
    }
    if (t.kind == T_NAME) {
        int width = size_width(t.text);
        if (width) {
            next(p);
            if (!is_punct(p, '[')) {
                error(p, "expected '[' after a width");
                return 0;
            }
            return parse_memory(p, width);
        }
        if (is_keyword(t.text)) {
            error(p, "unexpected keyword in expression");
            return 0;
        }
        expr *e = new_expr(p, E_NAME);
        strcpy(e->name, t.text);
        next(p);
        if (is_punct(p, '[')) {
            e->kind = E_INDEX;
            next(p);
            e->a = parse_expr(p, 0);
            nest(p, e, e->a);
            expect_punct(p, ']', "expected ']'");
        }
        return e;
    }
    error(p, "expected a value");
    return 0;
}

static const char *const PREFIX[] = {"-", "~", "+/", "-/", "%|", "%/", "%-", "/\\", "\\/", 0};

static expr *parse_unary(parser *p) {
    for (int i = 0; PREFIX[i]; i++)
        if (is_op(p, PREFIX[i])) {
            expr *e = new_expr(p, E_UNARY);
            strcpy(e->op, PREFIX[i]);
            next(p);
            if (++p->nesting > MAX_NESTING) {
                error(p, "this expression nests deeper than 256 levels");
                p->nesting--;
                return e;
            }
            e->a = parse_unary(p);
            p->nesting--;
            return nest(p, e, e->a);
        }
    return parse_primary(p);
}

static expr *binary(parser *p, const char *op, expr *a, expr *b) {
    expr *e = new_expr(p, E_BINARY);
    strcpy(e->op, op);
    if (a) {
        e->line = a->line;
        e->column = a->column;
    }
    e->a = a;
    e->b = b;
    nest(p, e, a);
    return nest(p, e, b);
}

static int match_any(parser *p, const char *const *ops) {
    for (int i = 0; ops[i]; i++)
        if (is_op(p, ops[i])) return 1;
    return 0;
}

static expr *parse_term(parser *p) {
    static const char *const ops[] = {"*", "/", "%", 0};
    expr *e = parse_unary(p);
    while (!p->failed && match_any(p, ops)) {
        char op[8];
        strcpy(op, p->cur.text);
        next(p);
        e = binary(p, op, e, parse_unary(p));
    }
    return e;
}

static expr *parse_additive(parser *p) {
    static const char *const ops[] = {"+", "-", 0};
    expr *e = parse_term(p);
    while (!p->failed && match_any(p, ops)) {
        char op[8];
        strcpy(op, p->cur.text);
        next(p);
        e = binary(p, op, e, parse_term(p));
    }
    return e;
}

static const char *const TRITOPS[] = {"&",  "|",  "^",   "~&",  "~|",  "**",  "/%",  "/+",
                                      "=&", "=|", "=^",  "=~&", "=~|", "=**", "=/%", "=/+", 0};

static expr *parse_tritwise(parser *p) {
    expr *e = parse_additive(p);
    while (!p->failed && match_any(p, TRITOPS)) {
        char op[8];
        strcpy(op, p->cur.text);
        next(p);
        e = binary(p, op, e, parse_additive(p));
    }
    return e;
}

static expr *parse_compare(parser *p) {
    expr *e = parse_tritwise(p);
    if (!p->failed && is_op(p, "<=>")) {
        next(p);
        e = binary(p, "<=>", e, parse_tritwise(p));
    }
    return e;
}

static int outcome_signs(const char *op, int *signs) {
    static const struct {
        const char *op;
        int s[3];
    } table[] = {{"<", {1, 0, 0}},  {"==", {0, 1, 0}}, {">", {0, 0, 1}}, {"<=", {1, 1, 0}},
                 {">=", {0, 1, 1}}, {"!=", {1, 0, 1}}, {":", {1, 1, 1}}};
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        if (strcmp(op, table[i].op) == 0) {
            memcpy(signs, table[i].s, sizeof table[i].s);
            return 1;
        }
    return 0;
}

static int at_outcome(parser *p) {
    token t = peek_token(p, 1);
    int signs[3];
    return t.kind == T_OP && outcome_signs(t.text, signs);
}

static expr *parse_quaternary(parser *p, expr *cond, int allow_labels) {
    expr *e = new_expr(p, E_QUAT);
    e->line = cond->line;
    e->column = cond->column;
    e->a = cond;
    nest(p, e, cond);
    next(p);
    int covered[3] = {0, 0, 0};
    while (!p->failed && at_outcome(p)) {
        while (p->cur.kind == T_NEWLINE) next(p);
        if (e->outcome_count == 3) {
            error(p, "a quaternary operator has at most three outcomes");
            break;
        }
        outcome *o = &e->outcomes[e->outcome_count++];
        o->line = p->cur.line;
        o->column = p->cur.column;
        int is_else = strcmp(p->cur.text, ":") == 0;
        outcome_signs(p->cur.text, o->signs);
        if (is_else)
            for (int s = 0; s < 3; s++) o->signs[s] = !covered[s];
        for (int s = 0; s < 3; s++)
            if (o->signs[s] && covered[s]) {
                error(p, "two outcomes cover the same result");
                return e;
            }
        for (int s = 0; s < 3; s++) covered[s] |= o->signs[s];
        next(p);
        if (p->cur.kind == T_LABEL) {
            if (!allow_labels) {
                error(p, "a label can only be an outcome of goto");
                return e;
            }
            strcpy(o->label, p->cur.text);
            next(p);
        } else {
            o->value = parse_expr(p, allow_labels);
            nest(p, e, o->value);
        }
        if (is_else) break;
    }
    if (!p->failed && (!covered[0] || !covered[1] || !covered[2])) {
        diag(p->result, e->line, e->column, "the outcomes must cover less, equal and greater");
        p->failed = 1;
    }
    return e;
}

static expr *parse_expr(parser *p, int allow_labels) {
    if (++p->nesting > MAX_NESTING) {
        error(p, "this expression nests deeper than 256 levels");
        p->nesting--;
        return 0;
    }
    expr *e = parse_compare(p);
    if (!p->failed && e && is_op(p, "?")) e = parse_quaternary(p, e, allow_labels);
    p->nesting--;
    return e;
}

static void push_stmt(parser *p, stmt s) {
    unit *u = p->u;
    if (u->stmt_count == u->stmt_capacity) u->stmts = realloc(u->stmts, sizeof *u->stmts * (size_t)(u->stmt_capacity = u->stmt_capacity * 2 + 16));
    u->stmts[u->stmt_count++] = s;
}

static int relation_of(const char *text, int *value, int *polarity) {
    static const struct {
        const char *t;
        int v, pol;
    } table[] = {{"<", -1, 1}, {"=", 0, 1}, {">", 1, 1}, {">=", -1, -1}, {"<=", 1, -1}, {"!=", 0, -1}};
    for (size_t i = 0; i < sizeof table / sizeof *table; i++)
        if (strcmp(text, table[i].t) == 0) {
            *value = table[i].v;
            *polarity = table[i].pol;
            return 1;
        }
    return 0;
}

static int parse_register_operand(parser *p, operand *o) {
    if (p->cur.kind != T_REG) {
        error(p, "expected a register");
        return 0;
    }
    o->kind = O_REG;
    o->reg_field = p->cur.reg_field;
    next(p);
    return 1;
}

static int parse_label_operand(parser *p, operand *o) {
    if (p->cur.kind != T_LABEL) {
        error(p, "expected a label");
        return 0;
    }
    o->kind = O_LABEL;
    strcpy(o->label, p->cur.text);
    next(p);
    return 1;
}

static int comma(parser *p) { return expect_punct(p, ',', "expected ','"); }

static void parse_instruction(parser *p, stmt *s) {
    int alias_relation;
    s->kind = S_INSTR;
    s->info = mnemonic_info(p->cur.text, &alias_relation);
    next(p);
    operand *o = s->operands;
    switch (s->info->format) {
        case TC_FMT_N:
            break;
        case TC_FMT_R:
            s->operand_count = parse_register_operand(p, &o[0]);
            break;
        case TC_FMT_RR:
            s->operand_count = 2;
            if (parse_register_operand(p, &o[0]) && comma(p)) parse_register_operand(p, &o[1]);
            break;
        case TC_FMT_RI:
        case TC_FMT_RS:
            s->operand_count = 2;
            if (parse_register_operand(p, &o[0]) && comma(p)) {
                o[1].kind = O_EXPR;
                o[1].value = parse_expr(p, 0);
            }
            break;
        case TC_FMT_M:
            s->operand_count = 2;
            if (parse_register_operand(p, &o[0]) && comma(p) && expect_punct(p, '[', "expected '['")) {
                o[1].kind = O_MEM;
                if (p->cur.kind == T_REG) {
                    o[1].base_field = p->cur.reg_field;
                    next(p);
                    if (is_op(p, "+") || is_op(p, "-")) {
                        int negative = is_op(p, "-");
                        next(p);
                        expr *v = parse_tritwise(p);
                        if (negative && v) {
                            expr *n = new_expr(p, E_UNARY);
                            strcpy(n->op, "-");
                            n->a = v;
                            v = n;
                        }
                        o[1].value = v;
                    }
                } else {
                    o[1].value = parse_expr(p, 0);
                }
                expect_punct(p, ']', "expected ']'");
            }
            break;
        case TC_FMT_J:
            s->operand_count = parse_label_operand(p, &o[0]);
            break;
        case TC_FMT_BT:
            s->operand_count = 2;
            o[0].kind = O_RELATION;
            if (alias_relation != 9) {
                o[0].relation_value = alias_relation;
                o[0].relation_polarity = 1;
                parse_label_operand(p, &o[1]);
            } else if (p->cur.kind == T_OP && relation_of(p->cur.text, &o[0].relation_value, &o[0].relation_polarity)) {
                next(p);
                if (comma(p)) parse_label_operand(p, &o[1]);
            } else {
                error(p, "expected a relation (<, =, >, <=, >=, !=)");
            }
            break;
        case TC_FMT_B3:
            s->operand_count = 3;
            if (parse_label_operand(p, &o[0]) && comma(p) && parse_label_operand(p, &o[1]) && comma(p))
                parse_label_operand(p, &o[2]);
            break;
        case TC_FMT_S:
            s->operand_count = 1;
            o[0].kind = O_EXPR;
            o[0].value = parse_expr(p, 0);
            break;
    }
}

static int *copy_ints(const int *src, int n) {
    int *out = malloc(sizeof(int) * (size_t)(n ? n : 1));
    memcpy(out, src, sizeof(int) * (size_t)n);
    return out;
}

static void parse_declaration(parser *p) {
    decl d;
    memset(&d, 0, sizeof d);
    d.line = p->cur.line;
    d.column = p->cur.column;
    d.is_const = is_word(p, "const");
    d.width = d.is_const ? 81 : size_width(p->cur.text);
    d.count = 1;
    next(p);
    if (p->cur.kind != T_NAME || is_keyword(p->cur.text)) {
        error(p, "expected a variable name");
        return;
    }
    strcpy(d.name, p->cur.text);
    next(p);
    int is_array = 0;
    expr *count = 0;
    if (!d.is_const && is_punct(p, '[')) {
        is_array = 1;
        next(p);
        if (!is_punct(p, ']')) count = parse_expr(p, 0);
        if (!expect_punct(p, ']', "expected ']'")) return;
    }
    if (is_op(p, "=")) {
        next(p);
        if (p->cur.kind == T_STRING) {
            if (!is_array) {
                error(p, "a string needs an array");
                return;
            }
            d.string = copy_ints(p->cur.string, p->cur.string_length);
            d.string_length = p->cur.string_length;
            next(p);
        } else if (is_punct(p, '{')) {
            if (!is_array) {
                error(p, "a list needs an array");
                return;
            }
            next(p);
            int capacity = 8;
            d.init = malloc(sizeof *d.init * (size_t)capacity);
            do {
                if (d.init_count && !expect_punct(p, ',', "expected ','")) return;
                if (d.init_count == capacity) d.init = realloc(d.init, sizeof *d.init * (size_t)(capacity *= 2));
                d.init[d.init_count++] = parse_expr(p, 0);
            } while (!p->failed && !is_punct(p, '}'));
            expect_punct(p, '}', "expected '}'");
        } else {
            d.init = malloc(sizeof *d.init);
            d.init[0] = parse_expr(p, 0);
            d.init_count = 1;
        }
    } else if (d.is_const) {
        error(p, "a constant needs a value");
        return;
    }
    if (is_array) {
        d.count = d.string ? d.string_length : d.init_count;
        if (count) {
            d.init = realloc(d.init, sizeof *d.init * (size_t)(d.init_count + 1));
            d.init[d.init_count] = count;
            d.count = -1;
        } else if (d.count == 0) {
            diag(p->result, d.line, d.column, "an array needs a length or an initializer");
            p->failed = 1;
        }
    }
    if (p->failed) return;
    unit *u = p->u;
    if (u->decl_count == u->decl_capacity) u->decls = realloc(u->decls, sizeof *u->decls * (size_t)(u->decl_capacity = u->decl_capacity * 2 + 8));
    u->decls[u->decl_count++] = d;
}

static int is_register_target(expr *e) { return e && e->kind == E_REG; }

static void parse_statement(parser *p) {
    stmt s;
    memset(&s, 0, sizeof s);
    s.line = p->cur.line;
    s.column = p->cur.column;
    if (p->cur.kind == T_LABEL) {
        s.kind = S_LABEL;
        strcpy(s.label, p->cur.text);
        p->internal = 1;
        if (strcmp(s.label, "Continue") == 0 || strcmp(s.label, "End") == 0) {
            error(p, "Continue and End are reserved labels");
            return;
        }
        p->internal = 1;
        next(p);
        push_stmt(p, s);
        return;
    }
    if (p->cur.kind == T_MNEMONIC) {
        if (!p->internal) {
            error(p, "instructions must come after the first label");
            return;
        }
        parse_instruction(p, &s);
        if (!p->failed) push_stmt(p, s);
        return;
    }
    if (p->cur.kind == T_NAME && (is_word(p, "const") || (size_width(p->cur.text) && (!p->internal || peek_token(p, 0).kind == T_NAME)))) {
        if (p->internal) {
            error(p, "declarations must come before the first label");
            return;
        }
        parse_declaration(p);
        return;
    }
    if (!p->internal) {
        error(p, "statements must come after the first label");
        return;
    }
    if (is_word(p, "call")) {
        next(p);
        s.kind = S_CALL;
        s.value = parse_expr(p, 0);
    } else if (is_word(p, "goto")) {
        next(p);
        s.kind = S_GOTO;
        if (p->cur.kind == T_LABEL && (peek_token(p, 0).kind == T_NEWLINE || peek_token(p, 0).kind == T_EOF)) {
            strcpy(s.label, p->cur.text);
            next(p);
        } else {
            s.value = parse_expr(p, 1);
            if (s.value && s.value->kind != E_QUAT) {
                diag(p->result, s.line, s.column, "goto needs a label or a quaternary operator yielding labels");
                p->failed = 1;
            }
        }
    } else if (is_word(p, "gosub")) {
        next(p);
        s.kind = S_GOSUB;
        if (p->cur.kind != T_LABEL) {
            error(p, "expected a label");
            return;
        }
        strcpy(s.label, p->cur.text);
        next(p);
    } else if (is_word(p, "return")) {
        next(p);
        s.kind = S_RETURN;
    } else if (is_word(p, "push") || is_word(p, "pop")) {
        s.kind = is_word(p, "push") ? S_PUSH : S_POP;
        next(p);
        if (p->cur.kind != T_REG) {
            error(p, "expected a register");
            return;
        }
        s.reg_field = p->cur.reg_field;
        next(p);
    } else if (is_word(p, "store") || is_word(p, "load")) {
        int store = is_word(p, "store");
        next(p);
        s.kind = S_ASSIGN;
        strcpy(s.op, "=");
        expr *address = 0, *reg = 0;
        if (store) {
            address = parse_tritwise(p);
            reg = parse_primary(p);
        } else {
            reg = parse_primary(p);
            address = parse_expr(p, 0);
        }
        if (!p->failed && !is_register_target(reg)) {
            error(p, "expected a register");
            return;
        }
        if (p->failed) return;
        expr *mem = new_expr(p, E_MEM);
        mem->a = address;
        mem->width = tc_view_trits((reg->reg_field + 4) / 9);
        mem->line = s.line;
        mem->column = s.column;
        s.target = store ? mem : reg;
        s.value = store ? reg : mem;
    } else {
        s.kind = S_ASSIGN;
        s.target = parse_primary(p);
        if (p->failed) return;
        if (s.target->kind == E_NUM || s.target->kind == E_ADDR) {
            diag(p->result, s.line, s.column, "this cannot be assigned to");
            p->failed = 1;
            return;
        }
        if (p->cur.kind != T_OP || p->cur.text[strlen(p->cur.text) - 1] != '=' || strcmp(p->cur.text, "==") == 0 ||
            strcmp(p->cur.text, "<=") == 0 || strcmp(p->cur.text, ">=") == 0 || strcmp(p->cur.text, "!=") == 0) {
            error(p, "expected an assignment");
            return;
        }
        strcpy(s.op, p->cur.text);
        next(p);
        s.value = parse_expr(p, 0);
    }
    if (!p->failed) push_stmt(p, s);
}

void parse_unit(const char *src, size_t length, unit *u, terry_result *result) {
    parser p;
    memset(&p, 0, sizeof p);
    memset(u, 0, sizeof *u);
    p.result = result;
    p.u = u;
    lexer_init(&p.lx, src, length, result);
    p.cur = lexer_next(&p.lx);
    while (p.cur.kind != T_EOF) {
        p.failed = 0;
        if (p.cur.kind == T_NEWLINE) {
            next(&p);
            continue;
        }
        if (p.cur.kind == T_BAD) {
            p.failed = 1;
        } else {
            parse_statement(&p);
        }
        if (!p.failed && p.cur.kind != T_NEWLINE && p.cur.kind != T_EOF) error(&p, "expected the end of the line");
        while (p.cur.kind != T_NEWLINE && p.cur.kind != T_EOF) next(&p);
    }
    free(p.cur.string);
}
