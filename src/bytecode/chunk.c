#include "chunk.h"

#include <stdio.h>

#include "object.h"

void just_chunk_init(JustChunk* chunk) {
    chunk->count = 0;
    chunk->capacity = 0;
    chunk->code = nullptr;
    chunk->lines = nullptr;
    just_value_array_init(&chunk->constants);
}

void just_chunk_free(JustHeap* heap, JustChunk* chunk) {
    JUST_FREE_ARRAY(heap, uint8_t, chunk->code, chunk->capacity);
    JUST_FREE_ARRAY(heap, int, chunk->lines, chunk->capacity);
    just_value_array_free(heap, &chunk->constants);
    just_chunk_init(chunk);
}

void just_chunk_write(JustHeap* heap, JustChunk* chunk, uint8_t byte, int line) {
    if (chunk->capacity < chunk->count + 1) {
        size_t old_capacity = chunk->capacity;
        chunk->capacity = JUST_GROW_CAPACITY(old_capacity);
        chunk->code = JUST_GROW_ARRAY(heap, uint8_t, chunk->code, old_capacity, chunk->capacity);
        chunk->lines = JUST_GROW_ARRAY(heap, int, chunk->lines, old_capacity, chunk->capacity);
    }

    chunk->code[chunk->count] = byte;
    chunk->lines[chunk->count] = line;
    chunk->count++;
}

size_t just_chunk_add_constant(JustHeap* heap, JustChunk* chunk, JustValue value) {
    for (size_t i = 0; i < chunk->constants.count; i++) {
        if (just_values_equal(chunk->constants.values[i], value)) {
            return i;
        }
    }
    just_value_array_write(heap, &chunk->constants, value);
    return chunk->constants.count - 1;
}

void just_chunk_write_constant(JustHeap* heap, JustChunk* chunk, JustValue value, int line) {
    size_t index = just_chunk_add_constant(heap, chunk, value);
    if (index <= UINT8_MAX) {
        just_chunk_write(heap, chunk, OP_CONSTANT, line);
        just_chunk_write(heap, chunk, (uint8_t)index, line);
    } else {
        just_chunk_write(heap, chunk, OP_CONSTANT_LONG, line);
        just_chunk_write(heap, chunk, (uint8_t)((index >> 8) & 0xffu), line);
        just_chunk_write(heap, chunk, (uint8_t)(index & 0xffu), line);
    }
}

static size_t simple_instruction(const char* name, size_t offset) {
    printf("%s\n", name);
    return offset + 1;
}

static size_t byte_instruction(const char* name, const JustChunk* chunk, size_t offset) {
    uint8_t slot = chunk->code[offset + 1];
    printf("%-18s %4u\n", name, (unsigned)slot);
    return offset + 2;
}

static size_t two_byte_instruction(const char* name, const JustChunk* chunk, size_t offset) {
    uint8_t a = chunk->code[offset + 1];
    uint8_t b = chunk->code[offset + 2];
    printf("%-18s %4u %4u\n", name, (unsigned)a, (unsigned)b);
    return offset + 3;
}

static size_t constant_instruction(const char* name, const JustChunk* chunk, size_t offset) {
    uint8_t constant = chunk->code[offset + 1];
    printf("%-18s %4u '", name, (unsigned)constant);
    just_value_print(chunk->constants.values[constant]);
    printf("'\n");
    return offset + 2;
}

static size_t constant_long_instruction(const char* name, const JustChunk* chunk, size_t offset) {
    uint16_t constant = (uint16_t)(((uint16_t)chunk->code[offset + 1] << 8) | chunk->code[offset + 2]);
    printf("%-18s %4u '", name, (unsigned)constant);
    just_value_print(chunk->constants.values[constant]);
    printf("'\n");
    return offset + 3;
}

static size_t jump_instruction(const char* name, int sign, const JustChunk* chunk, size_t offset) {
    uint16_t jump = (uint16_t)(((uint16_t)chunk->code[offset + 1] << 8) | chunk->code[offset + 2]);
    size_t target = (sign > 0) ? (offset + 3 + jump) : (offset + 3 - jump);
    printf("%-18s %4zu -> %zu\n", name, offset, target);
    return offset + 3;
}

static size_t for_jump_instruction(const char* name, int sign, const JustChunk* chunk, size_t offset) {
    uint8_t base = chunk->code[offset + 1];
    uint16_t jump = (uint16_t)(((uint16_t)chunk->code[offset + 2] << 8) | chunk->code[offset + 3]);
    size_t target = (sign > 0) ? (offset + 4 + jump) : (offset + 4 - jump);
    printf("%-18s base=%u %4zu -> %zu\n", name, (unsigned)base, offset, target);
    return offset + 4;
}

void just_chunk_disassemble(const JustChunk* chunk, const char* name) {
    printf("== %s ==\n", name);
    for (size_t offset = 0; offset < chunk->count;) {
        offset = just_chunk_disassemble_instruction(chunk, offset);
    }
}

size_t just_chunk_disassemble_instruction(const JustChunk* chunk, size_t offset) {
    printf("%04zu ", offset);
    if (offset > 0 && chunk->lines[offset] == chunk->lines[offset - 1]) {
        printf("   | ");
    } else {
        printf("%4d ", chunk->lines[offset]);
    }

    uint8_t instruction = chunk->code[offset];
    switch ((JustOpCode)instruction) {
        case OP_CONSTANT:      return constant_instruction("OP_CONSTANT", chunk, offset);
        case OP_CONSTANT_LONG: return constant_long_instruction("OP_CONSTANT_LONG", chunk, offset);
        case OP_NIL:           return simple_instruction("OP_NIL", offset);
        case OP_TRUE:          return simple_instruction("OP_TRUE", offset);
        case OP_FALSE:         return simple_instruction("OP_FALSE", offset);
        case OP_POP:           return simple_instruction("OP_POP", offset);
        case OP_DUP:           return simple_instruction("OP_DUP", offset);
        case OP_DUP2:          return simple_instruction("OP_DUP2", offset);

        case OP_GET_LOCAL:     return byte_instruction("OP_GET_LOCAL", chunk, offset);
        case OP_SET_LOCAL:     return byte_instruction("OP_SET_LOCAL", chunk, offset);
        case OP_GET_UPVALUE:   return byte_instruction("OP_GET_UPVALUE", chunk, offset);
        case OP_SET_UPVALUE:   return byte_instruction("OP_SET_UPVALUE", chunk, offset);
        case OP_GET_MODULE:     return constant_instruction("OP_GET_MODULE", chunk, offset);
        case OP_GET_MODULE_OPT: return constant_instruction("OP_GET_MODULE_OPT", chunk, offset);
        case OP_SET_MODULE:     return constant_instruction("OP_SET_MODULE", chunk, offset);
        case OP_ASSIGN_MODULE:  return constant_instruction("OP_ASSIGN_MODULE", chunk, offset);
        case OP_EXPORT_PUBLIC: return constant_instruction("OP_EXPORT_PUBLIC", chunk, offset);
        case OP_MAKE_READONLY: return simple_instruction("OP_MAKE_READONLY", offset);
        case OP_MAKE_ENUM:     return simple_instruction("OP_MAKE_ENUM", offset);

        case OP_NEW_TABLE:     return simple_instruction("OP_NEW_TABLE", offset);
        case OP_INIT_FIELD:    return simple_instruction("OP_INIT_FIELD", offset);
        case OP_APPEND_ARRAY:  return simple_instruction("OP_APPEND_ARRAY", offset);
        case OP_SPREAD_ARRAY:  return simple_instruction("OP_SPREAD_ARRAY", offset);
        case OP_SPREAD_TABLE:  return simple_instruction("OP_SPREAD_TABLE", offset);
        case OP_GET_TABLE:     return simple_instruction("OP_GET_TABLE", offset);
        case OP_SET_TABLE:     return simple_instruction("OP_SET_TABLE", offset);

        case OP_ADD:           return simple_instruction("OP_ADD", offset);
        case OP_SUB:           return simple_instruction("OP_SUB", offset);
        case OP_MUL:           return simple_instruction("OP_MUL", offset);
        case OP_DIV:           return simple_instruction("OP_DIV", offset);
        case OP_MOD:           return simple_instruction("OP_MOD", offset);
        case OP_NEGATE:        return simple_instruction("OP_NEGATE", offset);
        case OP_NOT:           return simple_instruction("OP_NOT", offset);
        case OP_LEN:           return simple_instruction("OP_LEN", offset);
        case OP_CONCAT:        return simple_instruction("OP_CONCAT", offset);

        case OP_BAND:          return simple_instruction("OP_BAND", offset);
        case OP_BOR:           return simple_instruction("OP_BOR", offset);
        case OP_BXOR:          return simple_instruction("OP_BXOR", offset);
        case OP_BNOT:          return simple_instruction("OP_BNOT", offset);
        case OP_SHL:           return simple_instruction("OP_SHL", offset);
        case OP_SHR:           return simple_instruction("OP_SHR", offset);

        case OP_EQUAL:         return simple_instruction("OP_EQUAL", offset);
        case OP_NOT_EQUAL:     return simple_instruction("OP_NOT_EQUAL", offset);
        case OP_LESS:          return simple_instruction("OP_LESS", offset);
        case OP_LESS_EQUAL:    return simple_instruction("OP_LESS_EQUAL", offset);
        case OP_GREATER:       return simple_instruction("OP_GREATER", offset);
        case OP_GREATER_EQUAL: return simple_instruction("OP_GREATER_EQUAL", offset);

        case OP_JUMP:          return jump_instruction("OP_JUMP", 1, chunk, offset);
        case OP_JUMP_IF_FALSE: return jump_instruction("OP_JUMP_IF_FALSE", 1, chunk, offset);
        case OP_JUMP_IF_TRUE:  return jump_instruction("OP_JUMP_IF_TRUE", 1, chunk, offset);
        case OP_LOOP:          return jump_instruction("OP_LOOP", -1, chunk, offset);
        case OP_FORPREP:       return for_jump_instruction("OP_FORPREP", 1, chunk, offset);
        case OP_FORLOOP:       return for_jump_instruction("OP_FORLOOP", -1, chunk, offset);

        case OP_CLOSURE: {
            offset++;
            uint8_t constant = chunk->code[offset++];
            printf("%-18s %4u ", "OP_CLOSURE", (unsigned)constant);
            just_value_print(chunk->constants.values[constant]);
            printf("\n");
            JustObjFunction* fn = JUST_AS_FUNCTION(chunk->constants.values[constant]);
            for (uint16_t j = 0; j < fn->upvalue_count; j++) {
                uint8_t is_local = chunk->code[offset++];
                uint8_t index = chunk->code[offset++];
                printf("%04zu      |                     %s %u\n",
                       offset - 2,
                       is_local ? "local" : "upvalue",
                       (unsigned)index);
            }
            return offset;
        }
        case OP_CLOSE_UPVALUE:     return simple_instruction("OP_CLOSE_UPVALUE", offset);
        case OP_REGISTER_OVERLOAD: return simple_instruction("OP_REGISTER_OVERLOAD", offset);
        case OP_DEFINE_METHOD:     return simple_instruction("OP_DEFINE_METHOD", offset);
        case OP_GET_METHOD:        return constant_instruction("OP_GET_METHOD", chunk, offset);
        case OP_PREP_ITER:         return simple_instruction("OP_PREP_ITER", offset);
        case OP_CALL:              return two_byte_instruction("OP_CALL", chunk, offset);
        case OP_CALL_NAMED: {
            uint8_t pos = chunk->code[offset + 1];
            uint8_t named = chunk->code[offset + 2];
            uint8_t expected = chunk->code[offset + 3];
            printf("%-18s %4u %4u %4u\n", "OP_CALL_NAMED", (unsigned)pos, (unsigned)named, (unsigned)expected);
            return offset + 4;
        }
        case OP_CALL_SPREAD: {
            uint8_t prefix = chunk->code[offset + 1];
            uint8_t named = chunk->code[offset + 2];
            uint8_t expected = chunk->code[offset + 3];
            printf("%-18s %4u %4u %4u\n", "OP_CALL_SPREAD", (unsigned)prefix, (unsigned)named, (unsigned)expected);
            return offset + 4;
        }
        case OP_RETURN:        return byte_instruction("OP_RETURN", chunk, offset);
    }

    printf("Unknown opcode %u\n", (unsigned)instruction);
    return offset + 1;
}
