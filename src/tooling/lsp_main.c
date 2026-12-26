#define _POSIX_C_SOURCE 200809L

#include "analyzer.h"
#include "ast.h"
#include "cli.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char* uri;
    char* text;
    JustAnalysisResult analysis;
} LspDocument;

static LspDocument* g_docs = nullptr;
static size_t g_doc_count = 0;

static void lsp_send_json(const char* json) {
    size_t len = strlen(json);
    printf("Content-Length: %zu\r\n\r\n%s", len, json);
    fflush(stdout);
}

static char* lsp_read_message(void) {
    size_t content_length = 0;
    char line[1024];
    while (fgets(line, (int)sizeof(line), stdin) != nullptr) {
        if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) {
            break;
        }
        if (strncmp(line, "Content-Length:", 15) == 0) {
            content_length = (size_t)strtoull(line + 15, nullptr, 10);
        }
    }
    if (content_length == 0) {
        return nullptr;
    }
    char* body = (char*)malloc(content_length + 1);
    if (body == nullptr) return nullptr;
    size_t nread = fread(body, 1, content_length, stdin);
    if (nread != content_length) {
        free(body);
        return nullptr;
    }
    body[content_length] = '\0';
    return body;
}

static const char* json_find_key(const char* json, const char* key) {
    char pat[128];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (p == nullptr) return nullptr;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') return nullptr;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static bool json_extract_int(const char* json, const char* key, int* out) {
    const char* p = json_find_key(json, key);
    if (p == nullptr) return false;
    if (*p != '-' && !isdigit((unsigned char)*p)) return false;
    *out = (int)strtol(p, nullptr, 10);
    return true;
}

static char* json_extract_string(const char* json, const char* key) {
    const char* p = json_find_key(json, key);
    if (p == nullptr || *p != '"') return nullptr;
    p++;
    size_t cap = 128;
    size_t len = 0;
    char* out = (char*)malloc(cap);
    if (out == nullptr) return nullptr;
    while (*p != '\0' && *p != '"') {
        char ch = *p++;
        if (ch == '\\' && *p != '\0') {
            char esc = *p++;
            switch (esc) {
                case 'n':  ch = '\n'; break;
                case 'r':  ch = '\r'; break;
                case 't':  ch = '\t'; break;
                case '"':  ch = '"';  break;
                case '\\': ch = '\\'; break;
                case '/':  ch = '/';  break;
                default:   ch = esc;  break;
            }
        }
        if (len + 2 >= cap) {
            cap *= 2;
            char* nb = (char*)realloc(out, cap);
            if (nb == nullptr) {
                free(out);
                return nullptr;
            }
            out = nb;
        }
        out[len++] = ch;
    }
    out[len] = '\0';
    return out;
}

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_append_n(StrBuf* sb, const char* s, size_t n) {
    if (sb->len + n + 1 > sb->cap) {
        size_t new_cap = sb->cap < 256 ? 256 : sb->cap * 2;
        while (new_cap < sb->len + n + 1) new_cap *= 2;
        char* nd = (char*)realloc(sb->data, new_cap);
        if (nd == nullptr) return;
        sb->data = nd;
        sb->cap = new_cap;
    }
    if (n > 0) memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_append(StrBuf* sb, const char* s) {
    sb_append_n(sb, s, strlen(s));
}

static void sb_append_json_str(StrBuf* sb, const char* s) {
    sb_append_n(sb, "\"", 1);
    for (const char* p = s; *p != '\0'; p++) {
        switch (*p) {
            case '"':  sb_append(sb, "\\\""); break;
            case '\\': sb_append(sb, "\\\\"); break;
            case '\n': sb_append(sb, "\\n");  break;
            case '\r': sb_append(sb, "\\r");  break;
            case '\t': sb_append(sb, "\\t");  break;
            default:   sb_append_n(sb, p, 1); break;
        }
    }
    sb_append_n(sb, "\"", 1);
}

static LspDocument* find_or_create_doc(const char* uri) {
    for (size_t i = 0; i < g_doc_count; i++) {
        if (strcmp(g_docs[i].uri, uri) == 0) {
            return &g_docs[i];
        }
    }
    LspDocument* nd = (LspDocument*)realloc(g_docs, sizeof(LspDocument) * (g_doc_count + 1));
    if (nd == nullptr) return nullptr;
    g_docs = nd;
    LspDocument* doc = &g_docs[g_doc_count++];
    memset(doc, 0, sizeof(*doc));
    doc->uri = strdup(uri);
    return doc;
}

static const char* uri_to_path(const char* uri) {
    if (strncmp(uri, "file://", 7) == 0) {
        return uri + 7;
    }
    return uri;
}

static void publish_diagnostics(LspDocument* doc) {
    StrBuf sb = {0};
    sb_append(&sb, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
    sb_append_json_str(&sb, doc->uri);
    sb_append(&sb, ",\"diagnostics\":[");
    for (size_t i = 0; i < doc->analysis.diag_count; i++) {
        const JustDiagnostic* d = &doc->analysis.diags[i];
        int l0 = d->line > 0 ? d->line - 1 : 0;
        if (i > 0) sb_append(&sb, ",");
        char hdr[160];
        snprintf(
            hdr,
            sizeof(hdr),
            "{\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":80}},\"severity\":%d,\"source\":\"just-ls\",\"message\":",
            l0,
            l0,
            (int)d->severity
        );
        sb_append(&sb, hdr);
        sb_append_json_str(&sb, d->message);
        sb_append(&sb, "}");
    }
    sb_append(&sb, "]}}");
    lsp_send_json(sb.data);
    free(sb.data);
}

static void update_document(const char* uri, const char* text) {
    LspDocument* doc = find_or_create_doc(uri);
    if (doc == nullptr) return;
    free(doc->text);
    doc->text = strdup(text);
    just_analysis_free(&doc->analysis);
    just_analyze_source(doc->text, uri_to_path(uri), nullptr, &doc->analysis);
    publish_diagnostics(doc);
}

static bool is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool is_chain_char(char c) {
    return is_ident_char(c) || c == '.' || c == ':' || c == '[' || c == ']' || c == '?';
}

static const char* find_line_bounds(const char* text, int line0, const char** out_end) {
    const char* p = text;
    int cur = 0;
    while (*p != '\0' && cur < line0) {
        if (*p == '\n') cur++;
        p++;
    }
    const char* end = p;
    while (*end != '\0' && *end != '\n') end++;
    *out_end = end;
    return p;
}

// Extracts full chain ending at cursor, e.g. "game.world.players[0].stats"
static bool extract_chain_at(const char* text, int line0, int col0, char* out, size_t out_size) {
    if (text == nullptr || out_size == 0) return false;
    const char* line_end = nullptr;
    const char* line_start = find_line_bounds(text, line0, &line_end);
    int line_len = (int)(line_end - line_start);
    if (col0 > line_len) col0 = line_len;
    if (col0 < 0) col0 = 0;

    int end = col0;
    while (end < line_len && is_ident_char(line_start[end])) end++;
    int start = end;
    while (start > 0 && is_chain_char(line_start[start - 1])) start--;
    while (start < end && !is_ident_char(line_start[start])) start++;
    if (end <= start) return false;

    size_t len = (size_t)(end - start);
    if (len >= out_size) len = out_size - 1;
    memcpy(out, line_start + start, len);
    out[len] = '\0';
    return true;
}

static bool extract_dot_chain_before(
    const char* text,
    int line0,
    int col0,
    char* out,
    size_t out_size,
    bool* out_is_colon
) {
    if (text == nullptr || out_size == 0) return false;
    const char* line_end = nullptr;
    const char* line_start = find_line_bounds(text, line0, &line_end);
    int line_len = (int)(line_end - line_start);
    if (col0 > line_len) col0 = line_len;

    int pos = col0;
    while (pos > 0 && is_ident_char(line_start[pos - 1])) pos--;
    if (pos == 0 || (line_start[pos - 1] != '.' && line_start[pos - 1] != ':')) {
        return false;
    }
    *out_is_colon = (line_start[pos - 1] == ':');
    int end = pos - 1;
    if (end > 0 && line_start[end - 1] == '?') end--;
    int start = end;
    while (start > 0 && is_chain_char(line_start[start - 1])) start--;
    while (start < end && !is_ident_char(line_start[start])) start++;
    if (end <= start) return false;

    size_t len = (size_t)(end - start);
    if (len >= out_size) len = out_size - 1;
    memcpy(out, line_start + start, len);
    out[len] = '\0';
    return true;
}

static void handle_hover(int id, const char* msg) {
    char* uri = json_extract_string(msg, "uri");
    int line0 = 0;
    int col0 = 0;
    (void)json_extract_int(msg, "line", &line0);
    (void)json_extract_int(msg, "character", &col0);

    LspDocument* doc = uri != nullptr ? find_or_create_doc(uri) : nullptr;
    free(uri);

    char chain[256];
    if (doc == nullptr || !extract_chain_at(doc->text, line0, col0, chain, sizeof(chain))) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
        lsp_send_json(resp);
        return;
    }

    JustShapeId sid = just_analysis_resolve_chain(&doc->analysis, chain, nullptr, nullptr);
    const JustAnalyzedSymbol* sym = just_analysis_find_symbol(&doc->analysis, chain);
    if (sid == JUST_SHAPE_UNKNOWN && sym == nullptr) {
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
        lsp_send_json(resp);
        return;
    }

    char shape_buf[512];
    just_shape_format(&doc->analysis.shapes, sid, shape_buf, sizeof(shape_buf), 0);

    StrBuf md = {0};
    sb_append(&md, "```justscript\n");
    if (sym != nullptr) {
        if (sym->modifiers & JUST_MOD_PUBLIC) sb_append(&md, "public ");
        if (sym->modifiers & JUST_MOD_CONST) sb_append(&md, "const ");
        if (sym->modifiers & JUST_MOD_READONLY) sb_append(&md, "readonly ");
        if (sym->kind == JUST_SYM_ENUM) sb_append(&md, "enum ");
    }
    sb_append(&md, chain);
    sb_append(&md, ": ");
    sb_append(&md, shape_buf);
    sb_append(&md, "\n```");

    StrBuf resp = {0};
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":", id);
    sb_append(&resp, hdr);
    sb_append_json_str(&resp, md.data);
    sb_append(&resp, "}}}");
    lsp_send_json(resp.data);
    free(md.data);
    free(resp.data);
}

static void handle_definition(int id, const char* msg) {
    char* uri = json_extract_string(msg, "uri");
    int line0 = 0;
    int col0 = 0;
    (void)json_extract_int(msg, "line", &line0);
    (void)json_extract_int(msg, "character", &col0);

    LspDocument* doc = uri != nullptr ? find_or_create_doc(uri) : nullptr;
    char chain[256];
    if (doc == nullptr || !extract_chain_at(doc->text, line0, col0, chain, sizeof(chain))) {
        free(uri);
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
        lsp_send_json(resp);
        return;
    }

    const char* def_file = nullptr;
    int def_line = 0;
    (void)just_analysis_resolve_chain(&doc->analysis, chain, &def_file, &def_line);
    if (def_line <= 0) {
        const JustAnalyzedSymbol* sym = just_analysis_find_symbol(&doc->analysis, chain);
        if (sym != nullptr) {
            def_line = sym->line;
            def_file = sym->def_file;
        }
    }
    if (def_line <= 0) {
        free(uri);
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
        lsp_send_json(resp);
        return;
    }

    char target_uri[1024];
    if (def_file != nullptr && strncmp(def_file, "file://", 7) != 0) {
        snprintf(target_uri, sizeof(target_uri), "file://%s", def_file);
    } else if (def_file != nullptr) {
        snprintf(target_uri, sizeof(target_uri), "%s", def_file);
    } else {
        snprintf(target_uri, sizeof(target_uri), "%s", uri);
    }

    int line_zero = def_line > 0 ? def_line - 1 : 0;
    StrBuf resp = {0};
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"uri\":", id);
    sb_append(&resp, hdr);
    sb_append_json_str(&resp, target_uri);
    char rng[160];
    snprintf(
        rng,
        sizeof(rng),
        ",\"range\":{\"start\":{\"line\":%d,\"character\":0},\"end\":{\"line\":%d,\"character\":0}}}}",
        line_zero,
        line_zero
    );
    sb_append(&resp, rng);
    lsp_send_json(resp.data);
    free(uri);
    free(resp.data);
}

static void handle_completion(int id, const char* msg) {
    char* uri = json_extract_string(msg, "uri");
    int line0 = 0;
    int col0 = 0;
    (void)json_extract_int(msg, "line", &line0);
    (void)json_extract_int(msg, "character", &col0);

    LspDocument* doc = uri != nullptr ? find_or_create_doc(uri) : nullptr;
    free(uri);

    StrBuf resp = {0};
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":[", id);
    sb_append(&resp, hdr);

    JustShapeId member_target = JUST_SHAPE_UNKNOWN;
    bool only_methods = false;

    // 1. First check tolerant-parser incomplete member sites on this line (works even mid-typing `a.b.c.`!)
    if (doc != nullptr) {
        int line1 = line0 + 1;
        for (size_t i = 0; i < doc->analysis.incomplete_count; i++) {
            const JustIncompleteSite* site = &doc->analysis.incomplete_sites[i];
            if (site->line == line1 && site->receiver_shape != JUST_SHAPE_UNKNOWN) {
                member_target = site->receiver_shape;
                only_methods = site->is_colon;
                break;
            }
        }
    }

    // 2. Fallback: resolve dotted/indexed chain before cursor on valid lines
    char chain[256];
    if (member_target == JUST_SHAPE_UNKNOWN && doc != nullptr &&
        extract_dot_chain_before(doc->text, line0, col0, chain, sizeof(chain), &only_methods)) {
        member_target = just_analysis_resolve_chain(&doc->analysis, chain, nullptr, nullptr);
    }

    if (doc != nullptr && member_target != JUST_SHAPE_UNKNOWN) {
        JustCompletionItem items[128];
        size_t n = just_shape_collect_completions(
            &doc->analysis.shapes, member_target, only_methods, items, 128
        );
        for (size_t i = 0; i < n; i++) {
            if (i > 0) sb_append(&resp, ",");
            char kb[32];
            sb_append(&resp, "{\"label\":");
            sb_append_json_str(&resp, items[i].label);
            snprintf(kb, sizeof(kb), ",\"kind\":%d,\"detail\":", items[i].lsp_kind);
            sb_append(&resp, kb);
            sb_append_json_str(&resp, items[i].detail != nullptr ? items[i].detail : "");
            sb_append(&resp, "}");
        }
        just_completion_items_free(items, n);
    } else if (doc != nullptr) {
        size_t count = 0;
        for (size_t i = 0; i < doc->analysis.symbol_count; i++) {
            const JustAnalyzedSymbol* sym = &doc->analysis.symbols[i];
            if (sym->name == nullptr) continue;
            if (count++ > 0) sb_append(&resp, ",");
            int kind = sym->kind == JUST_SYM_FUNCTION ? 3 : (sym->kind == JUST_SYM_ENUM ? 13 : 6);
            char detail[128];
            just_shape_format(&doc->analysis.shapes, sym->shape, detail, sizeof(detail), 0);
            char kb[32];
            sb_append(&resp, "{\"label\":");
            sb_append_json_str(&resp, sym->name);
            snprintf(kb, sizeof(kb), ",\"kind\":%d,\"detail\":", kind);
            sb_append(&resp, kb);
            sb_append_json_str(&resp, detail);
            sb_append(&resp, "}");
        }
    }

    sb_append(&resp, "]}");
    lsp_send_json(resp.data);
    free(resp.data);
}

int main(void) {
    bool shutdown_received = false;

    for (;;) {
        char* msg = lsp_read_message();
        if (msg == nullptr) {
            break;
        }
        char* method = json_extract_string(msg, "method");
        int id = -1;
        bool has_id = json_extract_int(msg, "id", &id);

        if (method != nullptr) {
            if (strcmp(method, "initialize") == 0 && has_id) {
                char resp[512];
                snprintf(
                    resp,
                    sizeof(resp),
                    "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":{\"capabilities\":{"
                    "\"textDocumentSync\":1,"
                    "\"hoverProvider\":true,"
                    "\"definitionProvider\":true,"
                    "\"completionProvider\":{\"triggerCharacters\":[\".\",\":\"]}"
                    "},\"serverInfo\":{\"name\":\"just-ls\",\"version\":\"%s\"}}}",
                    id,
                    JUST_VERSION
                );
                lsp_send_json(resp);
            } else if (strcmp(method, "textDocument/didOpen") == 0 ||
                       strcmp(method, "textDocument/didChange") == 0) {
                char* uri = json_extract_string(msg, "uri");
                char* text = json_extract_string(msg, "text");
                if (uri != nullptr && text != nullptr) {
                    update_document(uri, text);
                }
                free(uri);
                free(text);
            } else if (strcmp(method, "textDocument/hover") == 0 && has_id) {
                handle_hover(id, msg);
            } else if (strcmp(method, "textDocument/definition") == 0 && has_id) {
                handle_definition(id, msg);
            } else if (strcmp(method, "textDocument/completion") == 0 && has_id) {
                handle_completion(id, msg);
            } else if (strcmp(method, "shutdown") == 0 && has_id) {
                shutdown_received = true;
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"jsonrpc\":\"2.0\",\"id\":%d,\"result\":null}", id);
                lsp_send_json(resp);
            } else if (strcmp(method, "exit") == 0) {
                free(method);
                free(msg);
                break;
            }
        }

        free(method);
        free(msg);
    }

    for (size_t i = 0; i < g_doc_count; i++) {
        free(g_docs[i].uri);
        free(g_docs[i].text);
        just_analysis_free(&g_docs[i].analysis);
    }
    free(g_docs);
    return shutdown_received ? 0 : 1;
}
