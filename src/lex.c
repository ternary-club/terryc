#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

#define LITERAL_LIMIT_TRITS 162

static const char HEPT[] = "0123456789ABCDEFGHKMNPRTVXZ";

static const char *const OPS[] = {
    "<=>", "=~&", "=~|", "=**", "=/%", "=/+", "~&=", "~|=", "**=", "/%=", "/+=", "=&", "=|", "=^",
    "~&",   "~|",   "**",  "/%",  "/+",  "+/",  "-/",  "%|",  "%/",  "%-",  "/\\", "\\/", "<=", ">=", "==", "!=",
    "+=",   "-=",   "*=",  "/=",  "%=",  "&=",  "|=",  "^=",  "+",   "-",   "*",   "/",   "%",  "&",  "|",  "^",
    "~",    "<",    ">",   "=",   ":",   "?",   0};

static const struct {
    const char *alias;
    const char *target;
    int relation;
} ALIASES[] = {{"AND", "MIN", 9}, {"OR", "MAX", 9},  {"NAND", "NMIN", 9}, {"NOR", "NMAX", 9},
               {"NOT", "NEG", 9}, {"JMPN", "BRT", -1}, {"JMPZ", "BRT", 0},   {"JMPP", "BRT", 1}};

void diag(terry_result *result, int line, int column, const char *fmt, ...) {
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    result->diagnostics = realloc(result->diagnostics, (result->diagnostic_count + 1) * sizeof *result->diagnostics);
    terry_diagnostic *d = &result->diagnostics[result->diagnostic_count++];
    d->line = line;
    d->column = column;
    size_t n = strlen(buffer) + 1;
    d->message = malloc(n);
    memcpy(d->message, buffer, n);
}

const tc_instr_info *mnemonic_info(const char *word, int *relation_alias) {
    *relation_alias = 9;
    const tc_instr_info *info = tc_isa_by_mnemonic(word);
    if (info) return info;
    for (size_t i = 0; i < sizeof ALIASES / sizeof *ALIASES; i++)
        if (strcmp(word, ALIASES[i].alias) == 0) {
            *relation_alias = ALIASES[i].relation;
            return tc_isa_by_mnemonic(ALIASES[i].target);
        }
    return 0;
}

int is_mnemonic(const char *word) {
    int r;
    return mnemonic_info(word, &r) != 0;
}

void lexer_init(lexer *lx, const char *src, size_t length, terry_result *result) {
    lx->src = src;
    lx->length = length;
    lx->pos = 0;
    lx->line = 1;
    lx->column = 1;
    lx->result = result;
}

static int peek(lexer *lx, size_t ahead) { return lx->pos + ahead < lx->length ? (unsigned char)lx->src[lx->pos + ahead] : 0; }

static void advance(lexer *lx, size_t n) {
    for (size_t i = 0; i < n && lx->pos < lx->length; i++) {
        if (lx->src[lx->pos] == '\n') {
            lx->line++;
            lx->column = 1;
        } else if (((unsigned char)lx->src[lx->pos] & 0xc0) != 0x80) {
            lx->column++;
        }
        lx->pos++;
    }
}

static int ident_char(int c) { return isalnum(c) || c == '_'; }

static int read_escape(lexer *lx, int *out) {
    int c = peek(lx, 0);
    if (c != '\\') {
        int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        int value = extra == 3 ? c & 7 : extra == 2 ? c & 15 : extra == 1 ? c & 31 : c;
        advance(lx, 1);
        for (int i = 0; i < extra; i++) {
            value = (value << 6) | (peek(lx, 0) & 0x3f);
            advance(lx, 1);
        }
        *out = value;
        return 1;
    }
    int e = peek(lx, 1);
    advance(lx, 2);
    switch (e) {
        case 'n': *out = '\n'; return 1;
        case 't': *out = '\t'; return 1;
        case '\\': *out = '\\'; return 1;
        case '\'': *out = '\''; return 1;
        case '"': *out = '"'; return 1;
        default: return 0;
    }
}

static int digit_value(int base, int c) {
    if (base == 10 || base == 3) return isdigit(c) && c - '0' < base ? c - '0' : -1;
    if (base == -3) return c == 'N' ? -1 : c == '0' ? 0 : c == '1' ? 1 : -2;
    const char *p = strchr(HEPT, toupper(c));
    return c && p ? (int)(p - HEPT) : -1;
}

static token number(lexer *lx, token t) {
    int base = 10;
    if (peek(lx, 0) == '0' && (peek(lx, 1) == 't' || peek(lx, 1) == 'b' || peek(lx, 1) == 'h')) {
        base = peek(lx, 1) == 't' ? 3 : peek(lx, 1) == 'b' ? -3 : 27;
        advance(lx, 2);
    }
    int radix = base == -3 ? 3 : base;
    tc_big value = tc_big_from_i64(0), limit = tc_big_pow3(LITERAL_LIMIT_TRITS);
    int count = 0, bad = 0, large = 0;
    while (ident_char(peek(lx, 0))) {
        int d = digit_value(base, peek(lx, 0));
        if ((base == -3 && d == -2) || (base != -3 && d < 0))
            bad = 1;
        else if (!large) {
            value = tc_big_add(tc_big_mul(value, tc_big_from_i64(radix)), tc_big_from_i64(d));
            large = tc_big_cmp(value, limit) > 0 || tc_big_cmp(value, tc_big_neg(limit)) < 0;
        }
        count++;
        advance(lx, 1);
    }
    if (bad || count == 0) {
        diag(lx->result, t.line, t.column, "invalid digit in number literal");
        t.kind = T_BAD;
        return t;
    }
    if (large) {
        diag(lx->result, t.line, t.column, "number literal is too large");
        t.kind = T_BAD;
        return t;
    }
    t.kind = T_NUMBER;
    t.number = value;
    return t;
}

token lexer_next(lexer *lx) {
    for (;;) {
        int c = peek(lx, 0);
        if (c == ' ' || c == '\t' || c == '\r')
            advance(lx, 1);
        else if (c == '#')
            while (peek(lx, 0) && peek(lx, 0) != '\n') advance(lx, 1);
        else
            break;
    }
    token t;
    memset(&t, 0, sizeof t);
    t.line = lx->line;
    t.column = lx->column;
    int c = peek(lx, 0);
    if (!c) {
        t.kind = T_EOF;
        return t;
    }
    if (c == '\n') {
        advance(lx, 1);
        t.kind = T_NEWLINE;
        return t;
    }
    if (isdigit(c)) {
        int r = peek(lx, 1);
        int is_reg = ((c >= '1' && c <= '3' && r >= 'a' && r <= 'i') || (c == '9' && r >= 'a' && r <= 'c')) &&
                     !ident_char(peek(lx, 2));
        if (is_reg) {
            int view = c == '9' ? 4 : c - '0';
            int row = c == '9' ? (r - 'a') * 3 : r - 'a';
            t.kind = T_REG;
            t.reg_field = (row - 4) + 9 * view;
            t.text[0] = (char)c;
            t.text[1] = (char)r;
            advance(lx, 2);
            return t;
        }
        return number(lx, t);
    }
    if (isalpha(c) || c == '_') {
        size_t n = 0, length = 0;
        while (ident_char(peek(lx, 0))) {
            if (n < sizeof t.text - 1) t.text[n++] = (char)peek(lx, 0);
            length++;
            advance(lx, 1);
        }
        t.text[n] = 0;
        if (length > n) {
            diag(lx->result, t.line, t.column, "a name is longer than %d characters", (int)(sizeof t.text - 1));
            t.kind = T_BAD;
            return t;
        }
        if (isupper(c)) {
            int all_upper = 1;
            for (size_t i = 0; i < n; i++)
                if (islower((unsigned char)t.text[i])) all_upper = 0;
            t.kind = all_upper && is_mnemonic(t.text) ? T_MNEMONIC : T_LABEL;
        } else {
            t.kind = T_NAME;
        }
        return t;
    }
    if (c == '\'') {
        advance(lx, 1);
        int value;
        if (!read_escape(lx, &value) || peek(lx, 0) != '\'') {
            diag(lx->result, t.line, t.column, "invalid character literal");
            while (peek(lx, 0) && peek(lx, 0) != '\n' && peek(lx, 0) != '\'') advance(lx, 1);
            advance(lx, peek(lx, 0) == '\'');
            t.kind = T_BAD;
            return t;
        }
        advance(lx, 1);
        t.kind = T_NUMBER;
        t.number = tc_big_from_i64(value);
        return t;
    }
    if (c == '"') {
        advance(lx, 1);
        int capacity = 16;
        t.string = malloc(sizeof(int) * (size_t)capacity);
        while (peek(lx, 0) && peek(lx, 0) != '"' && peek(lx, 0) != '\n') {
            int value;
            if (!read_escape(lx, &value)) diag(lx->result, lx->line, lx->column, "invalid escape in string");
            if (t.string_length == capacity) t.string = realloc(t.string, sizeof(int) * (size_t)(capacity *= 2));
            t.string[t.string_length++] = value;
        }
        if (peek(lx, 0) != '"') {
            diag(lx->result, t.line, t.column, "unterminated string");
            t.kind = T_BAD;
            return t;
        }
        advance(lx, 1);
        t.kind = T_STRING;
        return t;
    }
    if (strchr("[](){},@", c)) {
        t.kind = T_PUNCT;
        t.text[0] = (char)c;
        advance(lx, 1);
        return t;
    }
    for (int i = 0; OPS[i]; i++) {
        size_t n = strlen(OPS[i]);
        if (lx->pos + n <= lx->length && strncmp(lx->src + lx->pos, OPS[i], n) == 0) {
            t.kind = T_OP;
            strcpy(t.text, OPS[i]);
            advance(lx, n);
            return t;
        }
    }
    int extra = c >= 0xf8 ? 0 : c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc2 ? 1 : 0;
    int valid = c < 0x80 || extra > 0;
    for (int i = 1; valid && i <= extra; i++) valid = (peek(lx, (size_t)i) & 0xc0) == 0x80;
    if (c < 0x20 || c == 0x7f)
        diag(lx->result, t.line, t.column, "unexpected character U+%04X", c);
    else if (valid)
        diag(lx->result, t.line, t.column, "unexpected character '%.*s'", extra + 1, lx->src + lx->pos);
    else
        diag(lx->result, t.line, t.column, "unexpected byte 0x%02X", c);
    advance(lx, valid ? (size_t)extra + 1 : 1);
    t.kind = T_BAD;
    return t;
}
