#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "path_utils.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

bool just_path_is_file(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

char* just_path_read_file_cstr(const char* path, size_t* out_len) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) {
        return nullptr;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz < 0) {
        fclose(f);
        return nullptr;
    }
    char* buf = (char*)malloc((size_t)sz + 1);
    if (buf == nullptr) {
        fclose(f);
        return nullptr;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);
    if (out_len != nullptr) {
        *out_len = n;
    }
    return buf;
}

void just_path_extract_dirname(const char* filepath, char* out_dir, size_t out_size) {
    const char* slash = strrchr(filepath, '/');
    if (slash == nullptr) {
        snprintf(out_dir, out_size, ".");
        return;
    }
    size_t len = (size_t)(slash - filepath);
    if (len == 0) {
        snprintf(out_dir, out_size, "/");
        return;
    }
    if (len >= out_size) {
        len = out_size - 1;
    }
    memcpy(out_dir, filepath, len);
    out_dir[len] = '\0';
}

bool just_path_has_suffix(const char* s, const char* suffix) {
    size_t slen = strlen(s);
    size_t ulen = strlen(suffix);
    return slen >= ulen && memcmp(s + slen - ulen, suffix, ulen) == 0;
}

bool just_path_resolve_candidate(
    const char* base_dir,
    const char* rel,
    char* out_path,
    size_t out_size
) {
    if (just_path_has_suffix(rel, ".jus")) {
        snprintf(out_path, out_size, "%s/%s", base_dir, rel);
        return just_path_is_file(out_path);
    }
    // 1. Try <base>/<rel>.jus
    snprintf(out_path, out_size, "%s/%s.jus", base_dir, rel);
    if (just_path_is_file(out_path)) {
        return true;
    }
    // 2. Try <base>/<rel>/init.jus
    snprintf(out_path, out_size, "%s/%s/init.jus", base_dir, rel);
    return just_path_is_file(out_path);
}

const char* just_path_canonicalize(const char* path, char* out_buf, size_t out_size) {
    char resolved[PATH_MAX];
#ifdef _WIN32
    if (_fullpath(resolved, path, sizeof(resolved)) != nullptr) {
        snprintf(out_buf, out_size, "%s", resolved);
        return out_buf;
    }
#else
    if (realpath(path, resolved) != nullptr) {
        snprintf(out_buf, out_size, "%s", resolved);
        return out_buf;
    }
#endif
    return path;
}
