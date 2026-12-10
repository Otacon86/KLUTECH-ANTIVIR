#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "kav.h"

#define KAV_CLAM_MAX_SIGS 2048U
#define KAV_CLAM_MAX_HEX 256U

typedef struct KavHdbEntry {
    unsigned char md5[16];
    unsigned long expected_size;
    char name[KAV_MATCH_NAME_SIZE];
} KavHdbEntry;

typedef struct KavNdbEntry {
    char name[KAV_MATCH_NAME_SIZE];
    unsigned char pattern[KAV_CLAM_MAX_HEX];
    unsigned char mask[KAV_CLAM_MAX_HEX];
    unsigned int length;
} KavNdbEntry;

static KavHdbEntry *g_hdb_entries = NULL;
static unsigned int g_hdb_count = 0;
static char g_hdb_cached_path[MAX_PATH] = "";

static KavNdbEntry *g_ndb_entries = NULL;
static unsigned int g_ndb_count = 0;
static char g_ndb_cached_path[MAX_PATH] = "";

static int hex_nibble(char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

static void trim_line_end(char *line)
{
    size_t len;

    if (line == NULL) {
        return;
    }
    len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) {
        line[--len] = '\0';
    }
}

static int join_path(char out[MAX_PATH], const char *dir, const char *file)
{
    size_t dlen;
    size_t flen;
    int need_sep;

    if (out == NULL || dir == NULL || file == NULL) {
        return 0;
    }
    dlen = strlen(dir);
    flen = strlen(file);
    need_sep = (dlen > 0 && dir[dlen - 1] != '\\' && dir[dlen - 1] != '/')
                   ? 1 : 0;
    if (dlen + (size_t)need_sep + flen >= MAX_PATH) {
        return 0;
    }
    memcpy(out, dir, dlen);
    if (need_sep) {
        out[dlen++] = '\\';
    }
    memcpy(out + dlen, file, flen + 1U);
    return 1;
}

static FILE *open_readonly_db(const char *path)
{
    DWORD attrs;

    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    attrs = GetFileAttributesA(path);
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return NULL;
    }
    return fopen(path, "rb");
}

static unsigned long estimate_file_lines(FILE *fp, unsigned long already_done)
{
    long current_pos;
    long end_pos;
    unsigned long approx_total;

    if (fp == NULL) {
        return already_done > 0 ? already_done : 1UL;
    }
    current_pos = ftell(fp);
    if (fseek(fp, 0L, SEEK_END) != 0) {
        return already_done + 256UL;
    }
    end_pos = ftell(fp);
    if (current_pos >= 0L) {
        (void)fseek(fp, current_pos, SEEK_SET);
    } else {
        rewind(fp);
    }
    if (end_pos <= 0L) {
        return already_done > 0 ? already_done : 1UL;
    }
    approx_total = (unsigned long)end_pos / 96UL;
    if (approx_total < already_done + 64UL) {
        approx_total = already_done + 64UL;
    }
    return approx_total;
}

static unsigned long count_lines_in_file(const char *path,
                                         KavScanProgressCallback progress,
                                         unsigned long *running_total,
                                         void *context)
{
    FILE *fp;
    static char line[KAV_LINE_SIZE];
    unsigned long count;
    unsigned long base_total;
    unsigned long est_total;

    count = 0;
    fp = open_readonly_db(path);
    if (fp == NULL) {
        return 0;
    }
    base_total = (running_total != NULL) ? *running_total : 0UL;
    est_total = base_total + estimate_file_lines(fp, 0UL);
    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        trim_line_end(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        ++count;
        if (running_total != NULL) {
            ++(*running_total);
        }
        if (progress != NULL && (count & 0x1ffU) == 0) {
            unsigned long cur;
            cur = base_total + count;
            if (cur >= est_total) {
                est_total = cur + 256UL;
            }
            if (progress("Lade KAVEXT...", path, cur, est_total,
                         0, 0, context) != 0) {
                break;
            }
        }
    }
    fclose(fp);
    return count;
}

static void free_hdb_cache(void)
{
    if (g_hdb_entries != NULL) {
        free(g_hdb_entries);
        g_hdb_entries = NULL;
    }
    g_hdb_count = 0;
    g_hdb_cached_path[0] = '\0';
}

static void free_ndb_cache(void)
{
    if (g_ndb_entries != NULL) {
        free(g_ndb_entries);
        g_ndb_entries = NULL;
    }
    g_ndb_count = 0;
    g_ndb_cached_path[0] = '\0';
}

void __cdecl kav_free_clamav_cache(void)
{
    free_hdb_cache();
    free_ndb_cache();
}

int __cdecl kav_count_clamav_signatures(const char *database_path,
                                        unsigned long *signature_count,
                                        KavScanProgressCallback progress,
                                        void *context)
{
    char candidate[MAX_PATH];
    unsigned long total;
    unsigned long part;

    if (signature_count == NULL) {
        kav_set_database_error(database_path, "invalid signature_count pointer",
                               ERROR_INVALID_PARAMETER);
        return KAV_SCAN_ERROR;
    }
    *signature_count = 0;
    if (database_path == NULL || database_path[0] == '\0') {
        kav_set_database_error(database_path, "empty database path",
                               ERROR_INVALID_PARAMETER);
        return KAV_SCAN_ERROR;
    }

    total = 0;
    if (join_path(candidate, database_path, "KAVEXT.HDB")) {
        part = count_lines_in_file(candidate, progress, &total, context);
        if (part == 0 && join_path(candidate, database_path, "Kavext.hdb")) {
            part = count_lines_in_file(candidate, progress, &total, context);
        }
        (void)part;
    }
    if (progress != NULL && progress("Lade KAVEXT...", database_path, total,
                                   total > 0 ? total + 128UL : 100UL,
                                   0, 0, context) != 0) {
        *signature_count = total;
        return KAV_SCAN_CANCELLED;
    }
    if (join_path(candidate, database_path, "KAVEXT.NDB")) {
        part = count_lines_in_file(candidate, progress, &total, context);
        if (part == 0 && join_path(candidate, database_path, "Kavext.ndb")) {
            part = count_lines_in_file(candidate, progress, &total, context);
        }
        (void)part;
    }

    *signature_count = total;
    if (total == 0) {
        kav_set_database_error(database_path,
                               "no signatures found in KAVEXT.HDB/KAVEXT.NDB",
                               ERROR_FILE_NOT_FOUND);
        return KAV_SCAN_ERROR;
    }
    kav_clear_database_error();
    return KAV_SCAN_OK;
}

static int parse_hdb_line(const char *line, KavHdbEntry *out)
{
    const char *p1;
    const char *p2;
    size_t hex_len;
    unsigned int i;
    int hi;
    int lo;

    p1 = strchr(line, ':');
    if (p1 == NULL) {
        return 0;
    }
    hex_len = (size_t)(p1 - line);
    if (hex_len != 32U) {
        return 0;
    }
    for (i = 0; i < 16U; ++i) {
        hi = hex_nibble(line[i * 2U]);
        lo = hex_nibble(line[i * 2U + 1U]);
        if (hi < 0 || lo < 0) {
            return 0;
        }
        out->md5[i] = (unsigned char)((hi << 4) | lo);
    }
    ++p1;
    p2 = strchr(p1, ':');
    if (p2 == NULL || p2 == p1) {
        return 0;
    }
    out->expected_size = strtoul(p1, NULL, 10);
    ++p2;
    if (*p2 == '\0') {
        return 0;
    }
    strncpy(out->name, p2, sizeof(out->name) - 1U);
    out->name[sizeof(out->name) - 1U] = '\0';
    return 1;
}

static int load_hdb_into_cache(const char *hdb_path)
{
    FILE *fp;
    static char line[KAV_LINE_SIZE];
    KavHdbEntry entry;

    if (strcmp(g_hdb_cached_path, hdb_path) == 0 && g_hdb_entries != NULL) {
        return 1;
    }
    free_hdb_cache();
    fp = open_readonly_db(hdb_path);
    if (fp == NULL) {
        return 0;
    }
    g_hdb_entries = (KavHdbEntry *)malloc(sizeof(KavHdbEntry) *
                                          KAV_CLAM_MAX_SIGS);
    if (g_hdb_entries == NULL) {
        fclose(fp);
        return 0;
    }
    while (fgets(line, (int)sizeof(line), fp) != NULL &&
           g_hdb_count < KAV_CLAM_MAX_SIGS) {
        trim_line_end(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (parse_hdb_line(line, &entry)) {
            g_hdb_entries[g_hdb_count++] = entry;
        }
    }
    fclose(fp);
    strncpy(g_hdb_cached_path, hdb_path, sizeof(g_hdb_cached_path) - 1U);
    g_hdb_cached_path[sizeof(g_hdb_cached_path) - 1U] = '\0';
    return 1;
}

int __cdecl kav_scan_hdb_named(const char *file_name, const char *hdb_path,
                               int *matches, char *matched_name,
                               size_t matched_name_size,
                               KavScanProgressCallback progress,
                               void *context)
{
    FILE *fp;
    static unsigned char buf[KAV_IO_SIZE];
    unsigned char digest[16];
    unsigned long total_size;
    KavMd5Context md5_ctx;
    size_t nread;
    unsigned int i;

    (void)progress;
    (void)context;
    if (matches != NULL) {
        *matches = 0;
    }
    if (matched_name != NULL && matched_name_size > 0) {
        matched_name[0] = '\0';
    }
    if (file_name == NULL || hdb_path == NULL) {
        return KAV_SCAN_ERROR;
    }
    if (!load_hdb_into_cache(hdb_path)) {
        return KAV_SCAN_ERROR;
    }
    if (g_hdb_count == 0) {
        return KAV_SCAN_OK;
    }

    fp = open_readonly_db(file_name);
    if (fp == NULL) {
        return KAV_SCAN_ERROR;
    }
    kav_md5_init(&md5_ctx);
    total_size = 0;
    while ((nread = fread(buf, 1U, sizeof(buf), fp)) > 0) {
        kav_md5_update(&md5_ctx, buf, (unsigned int)nread);
        total_size += (unsigned long)nread;
    }
    fclose(fp);
    kav_md5_final(digest, &md5_ctx);

    for (i = 0; i < g_hdb_count; ++i) {
        if (g_hdb_entries[i].expected_size != 0 &&
            g_hdb_entries[i].expected_size != total_size) {
            continue;
        }
        if (memcmp(g_hdb_entries[i].md5, digest, 16U) == 0) {
            if (matches != NULL) {
                *matches = 1;
            }
            if (matched_name != NULL && matched_name_size > 0) {
                strncpy(matched_name, g_hdb_entries[i].name,
                        matched_name_size - 1U);
                matched_name[matched_name_size - 1U] = '\0';
            }
            break;
        }
    }
    return KAV_SCAN_OK;
}

static int parse_ndb_line(const char *line, KavNdbEntry *out)
{
    const char *colon1;
    const char *colon2;
    const char *colon3;
    const char *hex_str;
    size_t name_len;
    size_t hex_len;
    unsigned int idx;
    int hi;
    int lo;

    colon1 = strchr(line, ':');
    if (colon1 == NULL || colon1 == line) {
        return 0;
    }
    colon2 = strchr(colon1 + 1, ':');
    if (colon2 == NULL) {
        return 0;
    }
    colon3 = strchr(colon2 + 1, ':');
    if (colon3 == NULL) {
        return 0;
    }

    name_len = (size_t)(colon1 - line);
    if (name_len >= sizeof(out->name)) {
        name_len = sizeof(out->name) - 1U;
    }
    memcpy(out->name, line, name_len);
    out->name[name_len] = '\0';

    hex_str = colon3 + 1;
    hex_len = strlen(hex_str);
    if (hex_len < 2U || (hex_len & 1U) != 0) {
        return 0;
    }
    out->length = 0;
    for (idx = 0; (size_t)(idx * 2U + 1U) < hex_len &&
                  out->length < KAV_CLAM_MAX_HEX; ++idx) {
        char c1;
        char c2;

        c1 = hex_str[idx * 2U];
        c2 = hex_str[idx * 2U + 1U];
        if ((c1 == '?' && c2 == '?') || c1 == '*' || c2 == '*') {
            out->pattern[out->length] = 0;
            out->mask[out->length] = 0;
            ++out->length;
            continue;
        }
        hi = hex_nibble(c1);
        lo = hex_nibble(c2);
        if (hi < 0 || lo < 0) {
            return 0;
        }
        out->pattern[out->length] = (unsigned char)((hi << 4) | lo);
        out->mask[out->length] = 0xffU;
        ++out->length;
    }
    return out->length > 0 ? 1 : 0;
}

static int load_ndb_into_cache(const char *ndb_path)
{
    FILE *fp;
    static char line[KAV_LINE_SIZE];
    KavNdbEntry entry;

    if (strcmp(g_ndb_cached_path, ndb_path) == 0 && g_ndb_entries != NULL) {
        return 1;
    }
    free_ndb_cache();
    fp = open_readonly_db(ndb_path);
    if (fp == NULL) {
        return 0;
    }
    g_ndb_entries = (KavNdbEntry *)malloc(sizeof(KavNdbEntry) *
                                          KAV_CLAM_MAX_SIGS);
    if (g_ndb_entries == NULL) {
        fclose(fp);
        return 0;
    }
    while (fgets(line, (int)sizeof(line), fp) != NULL &&
           g_ndb_count < KAV_CLAM_MAX_SIGS) {
        trim_line_end(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (parse_ndb_line(line, &entry)) {
            g_ndb_entries[g_ndb_count++] = entry;
        }
    }
    fclose(fp);
    strncpy(g_ndb_cached_path, ndb_path, sizeof(g_ndb_cached_path) - 1U);
    g_ndb_cached_path[sizeof(g_ndb_cached_path) - 1U] = '\0';
    return 1;
}

static int match_ndb_entry(const unsigned char *buf, size_t buf_len,
                           const KavNdbEntry *entry)
{
    size_t pos;
    unsigned int j;
    int ok;

    if (entry->length == 0 || buf_len < (size_t)entry->length) {
        return 0;
    }
    for (pos = 0; pos + (size_t)entry->length <= buf_len; ++pos) {
        ok = 1;
        for (j = 0; j < entry->length; ++j) {
            if (entry->mask[j] != 0 &&
                buf[pos + (size_t)j] != entry->pattern[j]) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            return 1;
        }
    }
    return 0;
}

int __cdecl kav_scan_ndb_named(const char *file_name, const char *ndb_path,
                               int *matches, char *matched_name,
                               size_t matched_name_size,
                               KavScanProgressCallback progress,
                               void *context)
{
    FILE *fp;
    static unsigned char buf[KAV_IO_SIZE];
    size_t nread;
    unsigned int i;

    (void)progress;
    (void)context;
    if (matches != NULL) {
        *matches = 0;
    }
    if (matched_name != NULL && matched_name_size > 0) {
        matched_name[0] = '\0';
    }
    if (file_name == NULL || ndb_path == NULL) {
        return KAV_SCAN_ERROR;
    }
    if (!load_ndb_into_cache(ndb_path)) {
        return KAV_SCAN_ERROR;
    }
    if (g_ndb_count == 0) {
        return KAV_SCAN_OK;
    }

    fp = open_readonly_db(file_name);
    if (fp == NULL) {
        return KAV_SCAN_ERROR;
    }
    while ((nread = fread(buf, 1U, sizeof(buf), fp)) > 0) {
        for (i = 0; i < g_ndb_count; ++i) {
            if (match_ndb_entry(buf, nread, &g_ndb_entries[i])) {
                if (matches != NULL) {
                    *matches = 1;
                }
                if (matched_name != NULL && matched_name_size > 0) {
                    strncpy(matched_name, g_ndb_entries[i].name,
                            matched_name_size - 1U);
                    matched_name[matched_name_size - 1U] = '\0';
                }
                fclose(fp);
                return KAV_SCAN_OK;
            }
        }
    }
    fclose(fp);
    return KAV_SCAN_OK;
}