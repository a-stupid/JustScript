#ifndef JUST_CHUNK_H
#define JUST_CHUNK_H

#include "common.h"
#include "memory.h"
#include "value.h"

typedef enum : uint8_t {
    OP_CONSTANT = 0,
    OP_CONSTANT_LONG,
    OP_NIL,
    OP_TRUE,
    OP_FALSE,
    OP_POP,
    OP_DUP,
    OP_DUP2,

    // Variables & Modifiers
    OP_GET_LOCAL,
    OP_SET_LOCAL,
    OP_GET_UPVALUE,
    OP_SET_UPVALUE,
    OP_GET_MODULE,
    OP_GET_MODULE_OPT,
    OP_SET_MODULE,
    OP_ASSIGN_MODULE,
    OP_EXPORT_PUBLIC,
    OP_MAKE_READONLY,
    OP_MAKE_ENUM,

    // Tables & Metatables
    OP_NEW_TABLE,
    OP_INIT_FIELD,
    OP_APPEND_ARRAY,
    OP_SPREAD_ARRAY,
    OP_SPREAD_TABLE,
    OP_GET_TABLE,
    OP_SET_TABLE,

    // Arithmetic & String
    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_NEGATE,
    OP_NOT,
    OP_LEN,
    OP_CONCAT,

    // 64-bit Bitwise
    OP_BAND,
    OP_BOR,
    OP_BXOR,
    OP_BNOT,
    OP_SHL,
    OP_SHR,

    // Comparison
    OP_EQUAL,
    OP_NOT_EQUAL,
    OP_LESS,
    OP_LESS_EQUAL,
    OP_GREATER,
    OP_GREATER_EQUAL,

    // Control Flow
    OP_JUMP,
    OP_JUMP_IF_FALSE,
    OP_JUMP_IF_TRUE,
    OP_LOOP,
    OP_FORPREP,           // operands: base_slot (u8), exit_jump (u16)
    OP_FORLOOP,           // operands: base_slot (u8), back_offset (u16)

    // Functions & Closures
    OP_CLOSURE,
    OP_CLOSE_UPVALUE,
    OP_REGISTER_OVERLOAD, // stack: [existing, closure] -> [closure_or_overload]
    OP_DEFINE_METHOD,     // stack: [target, key, closure] -> [] (auto-overloads raw field)
    OP_GET_METHOD,        // operand: method_name_const (u8); replaces [obj] with [method, obj]
    OP_PREP_ITER,         // wraps plain table without __call into pairs() iterator for `for k, v in tbl`
    OP_CALL,              // operands: arg_count (u8), expected_results (u8)
    OP_CALL_NAMED,        // operands: pos_count (u8), named_count (u8), expected_results (u8)
    OP_CALL_SPREAD,       // operands: prefix_count (u8), named_count (u8), expected_results (u8)
    OP_RETURN,            // operand: return_count (u8)
} JustOpCode;

typedef struct {
    size_t count;
    size_t capacity;
    uint8_t* code;
    int* lines;
    JustValueArray constants;
} JustChunk;

void just_chunk_init(JustChunk* chunk);
void just_chunk_free(JustHeap* heap, JustChunk* chunk);
void just_chunk_write(JustHeap* heap, JustChunk* chunk, uint8_t byte, int line);
[[nodiscard]] size_t just_chunk_add_constant(JustHeap* heap, JustChunk* chunk, JustValue value);
void just_chunk_write_constant(JustHeap* heap, JustChunk* chunk, JustValue value, int line);

void just_chunk_disassemble(const JustChunk* chunk, const char* name);
[[nodiscard]] size_t just_chunk_disassemble_instruction(const JustChunk* chunk, size_t offset);

#endif // JUST_CHUNK_H
