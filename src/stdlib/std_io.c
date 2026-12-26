#define _POSIX_C_SOURCE 200809L

#include "stdlib_internal.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "path_utils.h"

static int io_file_exists(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.file_exists expects a path string.");
        return -1;
    }
    just_vm_push(vm, JUST_BOOL(just_path_is_file(JUST_AS_CSTRING(argv[0]))));
    return 1;
}

static int io_read_file(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.read_file expects a path string.");
        return -1;
    }
    size_t len = 0;
    char* content = just_path_read_file_cstr(JUST_AS_CSTRING(argv[0]), &len);
    if (content == nullptr) {
        just_vm_runtime_error(vm, "io.read_file: cannot open '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }
    JustObjString* s = just_string_copy(&vm->heap, content, len);
    free(content);
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int io_write_file(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "io.write_file expects (path, content).");
        return -1;
    }
    FILE* f = fopen(JUST_AS_CSTRING(argv[0]), "wb");
    if (f == nullptr) {
        just_vm_runtime_error(vm, "io.write_file: cannot write '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }
    JustObjString* content = JUST_AS_STRING(argv[1]);
    fwrite(content->chars, 1, content->length, f);
    fclose(f);
    just_vm_push(vm, JUST_BOOL(true));
    return 1;
}

static int io_append_file(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 2 || !JUST_IS_STRING(argv[0]) || !JUST_IS_STRING(argv[1])) {
        just_vm_runtime_error(vm, "io.append_file expects (path, content).");
        return -1;
    }
    FILE* f = fopen(JUST_AS_CSTRING(argv[0]), "ab");
    if (f == nullptr) {
        just_vm_runtime_error(vm, "io.append_file: cannot append '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }
    JustObjString* content = JUST_AS_STRING(argv[1]);
    fwrite(content->chars, 1, content->length, f);
    fclose(f);
    just_vm_push(vm, JUST_BOOL(true));
    return 1;
}

static int io_read_line(JustVM* vm, int argc, JustValue* argv) {
    if (argc >= 1 && JUST_IS_STRING(argv[0])) {
        fputs(JUST_AS_CSTRING(argv[0]), stdout);
        fflush(stdout);
    }
    size_t cap = 128;
    size_t len = 0;
    char* line = (char*)malloc(cap);
    if (line == nullptr) {
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    int c;
    bool got_any = false;
    while ((c = fgetc(stdin)) != EOF) {
        got_any = true;
        if (c == '\n') break;
        if (len + 1 >= cap) {
            cap *= 2;
            char* next = (char*)realloc(line, cap);
            if (next == nullptr) {
                free(line);
                just_vm_push(vm, JUST_NIL());
                return 1;
            }
            line = next;
        }
        line[len++] = (char)c;
    }
    if (!got_any) {
        free(line);
        just_vm_push(vm, JUST_NIL());
        return 1;
    }
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        len--;
    }
    JustObjString* s = just_string_copy(&vm->heap, line, len);
    free(line);
    just_vm_push(vm, JUST_OBJ(s));
    return 1;
}

static int io_remove(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.remove expects a path string.");
        return -1;
    }
    bool ok = (remove(JUST_AS_CSTRING(argv[0])) == 0);
    just_vm_push(vm, JUST_BOOL(ok));
    return 1;
}

static int io_list_dir(JustVM* vm, int argc, JustValue* argv) {
    if (argc < 1 || !JUST_IS_STRING(argv[0])) {
        just_vm_runtime_error(vm, "io.list_dir expects a directory path string.");
        return -1;
    }
    DIR* dir = opendir(JUST_AS_CSTRING(argv[0]));
    if (dir == nullptr) {
        just_vm_runtime_error(vm, "io.list_dir: cannot open directory '%s'.", JUST_AS_CSTRING(argv[0]));
        return -1;
    }

    vm->heap.gc_suppress_depth++;
    JustObjTable* out = just_table_new(&vm->heap);
    double idx = 0.0;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        JustObjString* name = just_string_from_cstr(&vm->heap, ent->d_name);
        (void)just_table_rawset(&vm->heap, out, JUST_NUMBER(idx), JUST_OBJ(name));
        idx += 1.0;
    }
    closedir(dir);
    just_vm_push(vm, JUST_OBJ(out));
    vm->heap.gc_suppress_depth--;
    return 1;
}

JustObjTable* just_build_std_io(JustVM* vm) {
    JustObjTable* t = just_table_new(&vm->heap);
    just_stdlib_set_fn(vm, t, "file_exists", io_file_exists);
    just_stdlib_set_fn(vm, t, "read_file", io_read_file);
    just_stdlib_set_fn(vm, t, "write_file", io_write_file);
    just_stdlib_set_fn(vm, t, "append_file", io_append_file);
    just_stdlib_set_fn(vm, t, "read_line", io_read_line);
    just_stdlib_set_fn(vm, t, "remove", io_remove);
    just_stdlib_set_fn(vm, t, "list_dir", io_list_dir);
    just_table_make_readonly(t);
    return t;
}
