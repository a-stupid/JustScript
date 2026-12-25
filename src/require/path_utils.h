#ifndef JUST_PATH_UTILS_H
#define JUST_PATH_UTILS_H

#include "common.h"

[[nodiscard]] bool just_path_is_file(const char* path);
[[nodiscard]] char* just_path_read_file_cstr(const char* path, size_t* out_len);
void just_path_extract_dirname(const char* filepath, char* out_dir, size_t out_size);
[[nodiscard]] bool just_path_has_suffix(const char* s, const char* suffix);
[[nodiscard]] bool just_path_resolve_candidate(
    const char* base_dir,
    const char* rel,
    char* out_path,
    size_t out_size
);
[[nodiscard]] const char* just_path_canonicalize(
    const char* path,
    char* out_buf,
    size_t out_size
);

#endif // JUST_PATH_UTILS_H
