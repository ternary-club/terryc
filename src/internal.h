#ifndef TERRY_INTERNAL_H
#define TERRY_INTERNAL_H

#include <stdint.h>

#include "ternary/big.h"
#include "ternary/isa.h"
#include "terry/terry.h"

typedef enum {
    T_EOF,
    T_NEWLINE,
    T_LABEL,
    T_NAME,
    T_REG,
    T_NUMBER,
    T_STRING,
    T_OP,
    T_PUNCT,
    T_MNEMONIC,
    T_BAD
} token_kind;

typedef struct {
    token_kind kind;
    int line, column;
    char text[64];
    tc_big number;
    int reg_field;
    int *string;
    int string_length;
} token;

typedef struct {
    const char *src;
    size_t length, pos;
    int line, column;
    terry_result *result;
} lexer;

void lexer_init(lexer *lx, const char *src, size_t length, terry_result *result);
token lexer_next(lexer *lx);
void diag(terry_result *result, int line, int column, const char *fmt, ...);
int is_mnemonic(const char *word);
const tc_instr_info *mnemonic_info(const char *word, int *relation_alias);

typedef enum {
    E_NUM,
    E_NAME,
    E_REG,
    E_INDEX,
    E_MEM,
    E_ADDR,
    E_UNARY,
    E_BINARY,
    E_QUAT
} expr_kind;

typedef struct expr expr;

typedef struct {
    int signs[3];
    expr *value;
    char label[64];
    int line, column;
} outcome;

struct expr {
    expr_kind kind;
    int line, column;
    int height;
    tc_big number;
    char name[64];
    int reg_field;
    int width;
    char op[8];
    expr *a, *b;
    outcome outcomes[3];
    int outcome_count;
};

typedef enum {
    S_LABEL,
    S_ASSIGN,
    S_CALL,
    S_GOTO,
    S_GOSUB,
    S_RETURN,
    S_PUSH,
    S_POP,
    S_INSTR
} stmt_kind;

typedef enum { O_NONE, O_REG, O_EXPR, O_LABEL, O_MEM, O_RELATION } operand_kind;

typedef struct {
    operand_kind kind;
    int reg_field;
    int relation_value, relation_polarity;
    char label[64];
    expr *value;
    int base_field;
} operand;

typedef struct {
    stmt_kind kind;
    int line, column;
    char label[64];
    expr *target;
    expr *value;
    char op[8];
    int reg_field;
    const tc_instr_info *info;
    operand operands[3];
    int operand_count;
} stmt;

typedef struct {
    char name[64];
    int is_const;
    int width;
    int64_t count;
    expr **init;
    int init_count;
    int *string;
    int string_length;
    int line, column;
    int64_t address;
    int folding, folded;
    tc_big value;
} decl;

typedef struct {
    stmt *stmts;
    int stmt_count, stmt_capacity;
    decl *decls;
    int decl_count, decl_capacity;
} unit;

void parse_unit(const char *src, size_t length, unit *u, terry_result *result);
int generate(unit *u, const char *src, terry_result *result);

#endif
