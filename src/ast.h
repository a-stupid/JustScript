#ifndef JUST_AST_H
#define JUST_AST_H

#include "common.h"
#include "lexer.h"

typedef struct JustExpr JustExpr;
typedef struct JustStmt JustStmt;

// Modifier bitmask
enum : uint8_t {
    JUST_MOD_NONE     = 0,
    JUST_MOD_PUBLIC   = 1u << 0,
    JUST_MOD_LOCAL    = 1u << 1,
    JUST_MOD_CONST    = 1u << 2,
    JUST_MOD_READONLY = 1u << 3,
};

typedef struct {
    const char* name;
    size_t length;
    int line;
} JustIdent;

typedef struct {
    JustExpr** patterns;
    size_t pattern_count;
    bool is_wildcard;
    JustExpr* body_expr;  // non-null for `pat => expr`
    JustStmt* body_block; // non-null for `pat => { ... }`
    int line;
} JustMatchArm;

typedef struct {
    JustExpr* key;
    JustExpr* value;
} JustTableField;

typedef enum : uint8_t {
    EXPR_NIL = 0,
    EXPR_BOOL,
    EXPR_NUMBER,
    EXPR_STRING,
    EXPR_IDENT,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_LOGICAL,
    EXPR_TERNARY,
    EXPR_ASSIGN,
    EXPR_CALL,
    EXPR_FUNCTION,
    EXPR_MATCH,
    EXPR_TABLE_LITERAL,
    EXPR_INDEX,
    EXPR_SET_INDEX,
} JustExprKind;

struct JustExpr {
    JustExprKind kind;
    int line;
    union {
        bool boolean;
        double number;
        struct {
            const char* chars;
            size_t length;
        } string;
        JustIdent ident;
        struct {
            JustTokenType op;
            JustExpr* operand;
        } unary;
        struct {
            JustTokenType op;
            JustExpr* left;
            JustExpr* right;
        } binary;
        struct {
            JustTokenType op;
            JustExpr* left;
            JustExpr* right;
        } logical;
        struct {
            JustExpr* condition;
            JustExpr* then_branch;
            JustExpr* else_branch;
        } ternary;
        struct {
            JustTokenType op; // TOK_EQUAL or compound TOK_PLUS_EQUAL..TOK_GREATER_GREATER_EQUAL
            JustIdent target;
            JustExpr* value;
        } assign;
        struct {
            JustExpr* callee;
            JustExpr** args;
            size_t arg_count;
        } call;
        struct {
            JustIdent* params;
            size_t param_count;
            JustStmt* body; // STMT_BLOCK
        } function;
        struct {
            JustExpr* subject;
            JustMatchArm* arms;
            size_t arm_count;
        } match_expr;
        struct {
            JustTableField* fields;
            size_t field_count;
        } table_lit;
        struct {
            JustExpr* object;
            JustExpr* key;
        } index_expr;
        struct {
            JustTokenType op;
            JustExpr* object;
            JustExpr* key;
            JustExpr* value;
        } set_index;
    } as;
};

typedef enum : uint8_t {
    STMT_EXPR = 0,
    STMT_BLOCK,
    STMT_VAR_DECL,
    STMT_FUNCTION,
    STMT_IF,
    STMT_WHILE,
    STMT_DO_WHILE,
    STMT_FOR,
    STMT_FOR_IN,
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_RETURN,
} JustStmtKind;

struct JustStmt {
    JustStmtKind kind;
    int line;
    JustStmt* next;
    union {
        JustExpr* expr;
        struct {
            JustStmt* head;
            size_t count;
        } block;
        struct {
            uint8_t modifiers;
            JustIdent* names;
            size_t name_count;
            JustExpr** values;
            size_t value_count;
        } var_decl;
        struct {
            uint8_t modifiers;
            JustIdent name;
            JustIdent* params;
            size_t param_count;
            JustStmt* body; // STMT_BLOCK
        } function_decl;
        struct {
            JustExpr* condition;
            JustStmt* then_branch;
            JustStmt* else_branch;
        } if_stmt;
        struct {
            JustExpr* condition;
            JustStmt* body;
        } while_stmt;
        struct {
            JustStmt* body;
            JustExpr* condition;
        } do_while_stmt;
        struct {
            JustStmt* init;      // optional
            JustExpr* condition; // optional
            JustExpr* increment; // optional
            JustStmt* body;
        } for_stmt;
        struct {
            JustIdent* vars;
            size_t var_count;
            JustExpr* iterator;
            JustStmt* body;
        } for_in_stmt;
        struct {
            JustExpr** values;
            size_t value_count;
        } return_stmt;
    } as;
};

typedef struct {
    JustStmt* head;
    JustStmt* tail;
    size_t count;
} JustProgram;

void just_ast_dump_program(const JustProgram* program);
void just_ast_dump_stmt(const JustStmt* stmt, int indent);
void just_ast_dump_expr(const JustExpr* expr, int indent);

#endif // JUST_AST_H
