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
    JUST_MOD_CONST    = 1u << 1,
    JUST_MOD_READONLY = 1u << 2,
};

typedef struct {
    const char* name;
    size_t length;
    int line;
} JustIdent;

typedef struct {
    JustIdent name;
    JustExpr* default_expr; // nullptr if required/no default
} JustParam;

typedef struct {
    JustIdent name;  // valid iff is_named == true
    JustExpr* value;
    bool is_named;
    bool is_spread;
} JustCallArg;

typedef struct {
    JustExpr** patterns;
    size_t pattern_count;
    bool is_wildcard;
    JustExpr* body_expr;  // non-null for `pat => expr`
    JustStmt* body_block; // non-null for `pat => { ... }`
    int line;
} JustMatchArm;

typedef struct {
    JustExpr* key;   // nullptr for spread or dynamic array entry
    JustExpr* value;
    bool is_spread;
} JustTableField;

typedef struct {
    JustIdent name;
    JustExpr* value; // nullptr for auto-increment
} JustEnumMember;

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
    EXPR_ERROR,
    EXPR_INCOMPLETE_MEMBER,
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
            JustCallArg* args;
            size_t arg_count;
            bool is_method;
            bool is_optional;
            JustIdent method_name;
        } call;
        struct {
            JustIdent name; // optional debug name (name.name == nullptr if anonymous)
            JustParam* params;
            size_t param_count;
            bool is_variadic;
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
            bool is_array;
            bool has_spread;
        } table_lit;
        struct {
            JustExpr* object;
            JustExpr* key;
            bool is_optional;
        } index_expr;
        struct {
            JustTokenType op;
            JustExpr* object;
            JustExpr* key;
            JustExpr* value;
        } set_index;
        struct {
            JustExpr* object;
            bool is_colon;
            int column;
        } incomplete_member;
    } as;
};

typedef enum : uint8_t {
    STMT_EXPR = 0,
    STMT_BLOCK,
    STMT_VAR_DECL,
    STMT_FUNCTION,
    STMT_METHOD_DECL,
    STMT_ENUM,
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
            bool is_decl; // true for `:=` or modifier declarations (`const`/`public`/`readonly`)
            JustIdent* names;
            size_t name_count;
            JustExpr** values;
            size_t value_count;
        } var_decl;
        struct {
            uint8_t modifiers;
            JustIdent name;
            JustParam* params;
            size_t param_count;
            bool is_variadic;
            JustStmt* body; // STMT_BLOCK
        } function_decl;
        struct {
            JustExpr* target;
            JustExpr* key;
            JustExpr* fn_expr; // EXPR_FUNCTION
        } method_decl;
        struct {
            uint8_t modifiers;
            JustIdent name;
            JustEnumMember* members;
            size_t member_count;
        } enum_decl;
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
            JustIdent var;
            JustExpr* start;
            JustExpr* limit;
            JustExpr* step; // optional (defaults to 1)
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
