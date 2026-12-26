#include "ast.h"

#include <stdio.h>

static void print_indent(int indent) {
    for (int i = 0; i < indent; i++) {
        printf("  ");
    }
}

void just_ast_dump_expr(const JustExpr* expr, int indent) {
    if (expr == nullptr) {
        print_indent(indent);
        printf("(null)\n");
        return;
    }

    print_indent(indent);
    switch (expr->kind) {
        case EXPR_NIL:
            printf("Nil\n");
            break;
        case EXPR_BOOL:
            printf("Bool(%s)\n", expr->as.boolean ? "true" : "false");
            break;
        case EXPR_NUMBER:
            printf("Number(%.14g)\n", expr->as.number);
            break;
        case EXPR_STRING:
            printf("String(\"%.*s\")\n", (int)expr->as.string.length, expr->as.string.chars);
            break;
        case EXPR_IDENT:
            printf("Ident(%.*s)\n", (int)expr->as.ident.length, expr->as.ident.name);
            break;
        case EXPR_UNARY:
            printf("Unary(%s)\n", just_token_type_name(expr->as.unary.op));
            just_ast_dump_expr(expr->as.unary.operand, indent + 1);
            break;
        case EXPR_BINARY:
            printf("Binary(%s)\n", just_token_type_name(expr->as.binary.op));
            just_ast_dump_expr(expr->as.binary.left, indent + 1);
            just_ast_dump_expr(expr->as.binary.right, indent + 1);
            break;
        case EXPR_LOGICAL:
            printf("Logical(%s)\n", just_token_type_name(expr->as.logical.op));
            just_ast_dump_expr(expr->as.logical.left, indent + 1);
            just_ast_dump_expr(expr->as.logical.right, indent + 1);
            break;
        case EXPR_TERNARY:
            printf("Ternary(?:)\n");
            just_ast_dump_expr(expr->as.ternary.condition, indent + 1);
            just_ast_dump_expr(expr->as.ternary.then_branch, indent + 1);
            just_ast_dump_expr(expr->as.ternary.else_branch, indent + 1);
            break;
        case EXPR_ASSIGN:
            printf("Assign(%.*s %s)\n",
                   (int)expr->as.assign.target.length,
                   expr->as.assign.target.name,
                   just_token_type_name(expr->as.assign.op));
            just_ast_dump_expr(expr->as.assign.value, indent + 1);
            break;
        case EXPR_CALL:
            if (expr->as.call.is_method) {
                printf("MethodCall(:%.*s, %zu args)\n",
                       (int)expr->as.call.method_name.length,
                       expr->as.call.method_name.name,
                       expr->as.call.arg_count);
            } else {
                printf("Call(%zu args)\n", expr->as.call.arg_count);
            }
            just_ast_dump_expr(expr->as.call.callee, indent + 1);
            for (size_t i = 0; i < expr->as.call.arg_count; i++) {
                just_ast_dump_expr(expr->as.call.args[i].value, indent + 1);
            }
            break;
        case EXPR_FUNCTION:
            printf("FunctionExpr(%zu params)\n", expr->as.function.param_count);
            just_ast_dump_stmt(expr->as.function.body, indent + 1);
            break;
        case EXPR_MATCH:
            printf("Match(%zu arms)\n", expr->as.match_expr.arm_count);
            just_ast_dump_expr(expr->as.match_expr.subject, indent + 1);
            break;
        case EXPR_TABLE_LITERAL:
            printf("TableLiteral(%zu fields)\n", expr->as.table_lit.field_count);
            break;
        case EXPR_INDEX:
            printf("Index\n");
            just_ast_dump_expr(expr->as.index_expr.object, indent + 1);
            just_ast_dump_expr(expr->as.index_expr.key, indent + 1);
            break;
        case EXPR_SET_INDEX:
            printf("SetIndex(%s)\n", just_token_type_name(expr->as.set_index.op));
            just_ast_dump_expr(expr->as.set_index.object, indent + 1);
            just_ast_dump_expr(expr->as.set_index.key, indent + 1);
            just_ast_dump_expr(expr->as.set_index.value, indent + 1);
            break;
        case EXPR_ERROR:
            printf("Error\n");
            break;
        case EXPR_INCOMPLETE_MEMBER:
            printf("IncompleteMember(%s)\n", expr->as.incomplete_member.is_colon ? ":" : ".");
            just_ast_dump_expr(expr->as.incomplete_member.object, indent + 1);
            break;
    }
}

void just_ast_dump_stmt(const JustStmt* stmt, int indent) {
    if (stmt == nullptr) {
        return;
    }
    print_indent(indent);
    switch (stmt->kind) {
        case STMT_EXPR:
            printf("ExprStmt\n");
            just_ast_dump_expr(stmt->as.expr, indent + 1);
            break;
        case STMT_BLOCK:
            printf("Block(%zu stmts)\n", stmt->as.block.count);
            for (const JustStmt* s = stmt->as.block.head; s != nullptr; s = s->next) {
                just_ast_dump_stmt(s, indent + 1);
            }
            break;
        case STMT_VAR_DECL:
            printf("VarDecl(mods=0x%x, names=%zu, vals=%zu)\n",
                   stmt->as.var_decl.modifiers,
                   stmt->as.var_decl.name_count,
                   stmt->as.var_decl.value_count);
            break;
        case STMT_FUNCTION:
            printf("FnDecl(%.*s, mods=0x%x, params=%zu%s)\n",
                   (int)stmt->as.function_decl.name.length,
                   stmt->as.function_decl.name.name,
                   stmt->as.function_decl.modifiers,
                   stmt->as.function_decl.param_count,
                   stmt->as.function_decl.is_variadic ? ", variadic" : "");
            just_ast_dump_stmt(stmt->as.function_decl.body, indent + 1);
            break;
        case STMT_METHOD_DECL:
            printf("MethodDecl\n");
            just_ast_dump_expr(stmt->as.method_decl.target, indent + 1);
            just_ast_dump_expr(stmt->as.method_decl.key, indent + 1);
            just_ast_dump_expr(stmt->as.method_decl.fn_expr, indent + 1);
            break;
        case STMT_ENUM:
            printf("EnumDecl(%.*s, mods=0x%x, members=%zu)\n",
                   (int)stmt->as.enum_decl.name.length,
                   stmt->as.enum_decl.name.name,
                   stmt->as.enum_decl.modifiers,
                   stmt->as.enum_decl.member_count);
            break;
        case STMT_IF:
            printf("IfStmt\n");
            just_ast_dump_expr(stmt->as.if_stmt.condition, indent + 1);
            just_ast_dump_stmt(stmt->as.if_stmt.then_branch, indent + 1);
            if (stmt->as.if_stmt.else_branch != nullptr) {
                just_ast_dump_stmt(stmt->as.if_stmt.else_branch, indent + 1);
            }
            break;
        case STMT_WHILE:
            printf("WhileStmt\n");
            just_ast_dump_expr(stmt->as.while_stmt.condition, indent + 1);
            just_ast_dump_stmt(stmt->as.while_stmt.body, indent + 1);
            break;
        case STMT_DO_WHILE:
            printf("DoWhileStmt\n");
            just_ast_dump_stmt(stmt->as.do_while_stmt.body, indent + 1);
            just_ast_dump_expr(stmt->as.do_while_stmt.condition, indent + 1);
            break;
        case STMT_FOR:
            printf("ForStmt(%.*s)\n",
                   (int)stmt->as.for_stmt.var.length,
                   stmt->as.for_stmt.var.name);
            just_ast_dump_stmt(stmt->as.for_stmt.body, indent + 1);
            break;
        case STMT_FOR_IN:
            printf("ForInStmt(%zu vars)\n", stmt->as.for_in_stmt.var_count);
            just_ast_dump_stmt(stmt->as.for_in_stmt.body, indent + 1);
            break;
        case STMT_BREAK:
            printf("Break\n");
            break;
        case STMT_CONTINUE:
            printf("Continue\n");
            break;
        case STMT_RETURN:
            printf("Return(%zu vals)\n", stmt->as.return_stmt.value_count);
            for (size_t i = 0; i < stmt->as.return_stmt.value_count; i++) {
                just_ast_dump_expr(stmt->as.return_stmt.values[i], indent + 1);
            }
            break;
    }
}

void just_ast_dump_program(const JustProgram* program) {
    printf("Program (%zu stmts)\n", program->count);
    for (const JustStmt* stmt = program->head; stmt != nullptr; stmt = stmt->next) {
        just_ast_dump_stmt(stmt, 1);
    }
}
