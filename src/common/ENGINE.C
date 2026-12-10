#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "kav.h"

#define KAV_DATABASE_ERROR_SIZE (MAX_PATH + 192)
#define KAV_DATABASE_ROOT_COUNT 6

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
#define FILE_ATTRIBUTE_REPARSE_POINT 0x00000400UL
#endif

typedef struct KavTreeScanContext {
    const char *database_name;
    const KavSignature *signatures;
    unsigned long signature_count;
    KavScanProgressCallback callback;
    void *callback_context;
    KavScanFindingCallback finding_callback;
    void *finding_context;
    unsigned long total_files;
    unsigned long files_checked;
    unsigned long files_skipped;
    unsigned long findings;
    int had_errors;
} KavTreeScanContext;

static char g_database_error[KAV_DATABASE_ERROR_SIZE];

void kav_set_database_error(const char *path, const char *operation,
                            DWORD error)
{
    const char *error_path;
    const char *error_operation;
    size_t needed;

    error_path = path == NULL ? "(unknown database path)" : path;
    error_operation = operation == NULL ? "database operation failed"
                                        : operation;
    needed = strlen(error_path) + strlen(error_operation) + 32;
    if (needed < KAV_DATABASE_ERROR_SIZE) {
        wsprintfA(g_database_error, "%s: %s (GetLastError=%lu)",
                  error_path, error_operation, (unsigned long)error);
    } else {
        wsprintfA(g_database_error, "%*.*s: %*.*s (GetLastError=%lu)",
                  (int)(KAV_DATABASE_ERROR_SIZE / 2 - 1),
                  (int)(KAV_DATABASE_ERROR_SIZE / 2 - 1), error_path,
                  (int)(KAV_DATABASE_ERROR_SIZE / 2 - 1),
                  (int)(KAV_DATABASE_ERROR_SIZE / 2 - 1), error_operation,
                  (unsigned long)error);
    }
    OutputDebugStringA("KLUTECH ANTIVIR: ");
    OutputDebugStringA(g_database_error);
    OutputDebugStringA("\r\n");
    SetLastError(error);
}

const char *kav_get_database_error(void)
{
    return g_database_error[0] == '\0' ? NULL : g_database_error;
}

void kav_clear_database_error(void)
{
    g_database_error[0] = '\0';
}

static int append_path(char output[MAX_PATH], const char *parent,
                       const char *name)
{
    size_t parent_length;
    size_t name_length;
    size_t separator_length;

    parent_length = strlen(parent);
    name_length = strlen(name);
    separator_length = 0;
    if (parent_length > 0 &&
        parent[parent_length - 1] != '\\' &&
        parent[parent_length - 1] != '/') {
        separator_length = 1;
    }
    if (parent_length + separator_length + name_length >= MAX_PATH) {
        return 0;
    }
    memcpy(output, parent, parent_length);
    if (separator_length != 0) {
        output[parent_length++] = '\\';
    }
    memcpy(output + parent_length, name, name_length + 1);
    return 1;
}

static void copy_signature_name(char *destination, unsigned int capacity,
                                const char *name)
{
    unsigned int length;

    if (destination == NULL || capacity == 0) {
        return;
    }
    length = 0;
    while (length + 1U < capacity && name[length] != '\0') {
        destination[length] = name[length];
        ++length;
    }
    destination[length] = '\0';
}

static int parse_database_date(const char *line, char date[11])
{
    static const unsigned char month_days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    const char *value;
    unsigned int index;
    unsigned int year;
    unsigned int month;
    unsigned int day;
    unsigned int maximum_day;

    if (strncmp(line, "# DATE=", 7) != 0) {
        return 0;
    }
    value = line + 7;
    if (strlen(value) != 10 || value[4] != '-' || value[7] != '-') {
        return -1;
    }
    for (index = 0; index < 10; ++index) {
        if (index != 4 && index != 7 &&
            (value[index] < '0' || value[index] > '9')) {
            return -1;
        }
    }
    year = (unsigned int)(value[0] - '0') * 1000U +
           (unsigned int)(value[1] - '0') * 100U +
           (unsigned int)(value[2] - '0') * 10U +
           (unsigned int)(value[3] - '0');
    month = (unsigned int)(value[5] - '0') * 10U +
            (unsigned int)(value[6] - '0');
    day = (unsigned int)(value[8] - '0') * 10U +
          (unsigned int)(value[9] - '0');
    if (year == 0 || month < 1U || month > 12U) {
        return -1;
    }
    maximum_day = month_days[month - 1U];
    if (month == 2U &&
        (year % 400U == 0U || (year % 4U == 0U && year % 100U != 0U))) {
        maximum_day = 29U;
    }
    if (day < 1U || day > maximum_day) {
        return -1;
    }
    memcpy(date, value, 10);
    date[10] = '\0';
    return 1;
}

static void keep_latest_date(char destination[11], const char source[11])
{
    if (source[0] != '\0' &&
        (destination[0] == '\0' || strcmp(source, destination) > 0)) {
        memcpy(destination, source, 11);
    }
}

static void file_modified_date(const char *path, char date[11])
{
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    SYSTEMTIME modified;

    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &attributes) ||
        !FileTimeToSystemTime(&attributes.ftLastWriteTime, &modified)) {
        return;
    }
    wsprintfA(date, "%04u-%02u-%02u", (unsigned int)modified.wYear,
              (unsigned int)modified.wMonth, (unsigned int)modified.wDay);
}

static int append_loaded_signature(KavSignature **signatures,
                                   unsigned long *count,
                                   unsigned long *capacity,
                                   const KavSignature *signature)
{
    KavSignature *resized;
    unsigned long new_capacity;

    if (*count == *capacity) {
        new_capacity = *capacity == 0 ? 32UL : *capacity * 2UL;
        if (new_capacity < *capacity ||
            new_capacity > (unsigned long)(0xffffffffUL /
                                            sizeof(**signatures))) {
            return 0;
        }
        resized = (KavSignature *)realloc(*signatures,
                    (size_t)new_capacity * sizeof(**signatures));
        if (resized == NULL) {
            return 0;
        }
        *signatures = resized;
        *capacity = new_capacity;
    }
    (*signatures)[(*count)++] = *signature;
    return 1;
}

static int load_signature_file(const char *database_name,
                               KavSignature **signatures,
                               unsigned long *count,
                               unsigned long *capacity,
                               char database_date[11],
                               char fallback_date[11])
{
    FILE *database;
    HANDLE probe;
    char line[KAV_LINE_SIZE];
    char modified_date[11];
    KavSignature signature;
    unsigned long line_number;
    size_t length;
    int parsed;
    DWORD error;

    probe = CreateFileA(database_name, GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (probe == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        kav_set_database_error(database_name, "CreateFileA failed", error);
        fprintf(stderr, "%s: CreateFileA failed (GetLastError=%lu)\n",
                database_name, (unsigned long)error);
        return 0;
    }
    CloseHandle(probe);
    SetLastError(NO_ERROR);
    database = fopen(database_name, "r");
    if (database == NULL) {
        error = GetLastError();
        kav_set_database_error(database_name, "fopen failed", error);
        fprintf(stderr,
                "%s: fopen failed (GetLastError=%lu, errno=%d)\n",
                database_name, (unsigned long)error, errno);
        return 0;
    }
    modified_date[0] = '\0';
    file_modified_date(database_name, modified_date);
    keep_latest_date(fallback_date, modified_date);
    line_number = 0;
    while (fgets(line, sizeof(line), database) != NULL) {
        ++line_number;
        length = strlen(line);
        if (length == sizeof(line) - 1U && line[length - 1U] != '\n') {
            fprintf(stderr, "%s:%lu: overlong database line\n",
                    database_name, line_number);
            fclose(database);
            kav_set_database_error(database_name,
                                   "overlong database line",
                                   ERROR_INVALID_DATA);
            return 0;
        }
        if (length > 0 && line[length - 1U] == '\n') {
            line[--length] = '\0';
        }
        if (length > 0 && line[length - 1U] == '\r') {
            line[--length] = '\0';
        }
        if (line[0] == '#') {
            char comment_date[11];

            parsed = parse_database_date(line, comment_date);
            if (parsed < 0) {
                fprintf(stderr, "%s:%lu: invalid database date\n",
                        database_name, line_number);
                fclose(database);
                kav_set_database_error(database_name,
                                       "invalid database date",
                                       ERROR_INVALID_DATA);
                return 0;
            }
            if (parsed > 0) {
                keep_latest_date(database_date, comment_date);
            }
            continue;
        }
        parsed = kav_parse_signature(line, &signature);
        if (parsed < 0) {
            fprintf(stderr, "%s:%lu: invalid signature line\n",
                    database_name, line_number);
            fclose(database);
            kav_set_database_error(database_name,
                                   "invalid signature line",
                                   ERROR_INVALID_DATA);
            return 0;
        }
        if (parsed > 0 &&
            !append_loaded_signature(signatures, count, capacity,
                                     &signature)) {
            fprintf(stderr, "%s: not enough memory to load signatures\n",
                    database_name);
            fclose(database);
            kav_set_database_error(database_name,
                                   "not enough memory to load signatures",
                                   ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
    }
    if (ferror(database)) {
        error = GetLastError();
        fprintf(stderr, "%s: error reading signature database\n",
                database_name);
        fclose(database);
        kav_set_database_error(database_name,
                               "error reading signature database", error);
        return 0;
    }
    if (fclose(database) != 0) {
        error = GetLastError();
        kav_set_database_error(database_name,
                               "closing signature database failed", error);
        return 0;
    }
    return 1;
}

int kav_load_signature_file(const char *database_name,
                            KavSignature **signatures,
                            unsigned long *signature_count,
                            char database_date[11])
{
    unsigned long capacity;
    char fallback_date[11];
    int loaded;

    if (database_name == NULL || signatures == NULL ||
        signature_count == NULL || database_date == NULL) {
        return KAV_SCAN_ERROR;
    }
    kav_clear_database_error();
    *signatures = NULL;
    *signature_count = 0;
    memset(database_date, 0, 11);
    memset(fallback_date, 0, sizeof(fallback_date));
    capacity = 0;
    loaded = load_signature_file(database_name, signatures, signature_count,
                                  &capacity, database_date, fallback_date);
    if (!loaded || *signature_count == 0) {
        if (loaded && *signature_count == 0) {
            fprintf(stderr, "%s: database contains no signatures\n",
                    database_name);
            kav_set_database_error(database_name,
                                   "database contains no signatures",
                                   ERROR_INVALID_DATA);
        }
        free(*signatures);
        *signatures = NULL;
        *signature_count = 0;
        return KAV_SCAN_ERROR;
    }
    if (database_date[0] == '\0') {
        memcpy(database_date, fallback_date, 11);
    }
    return KAV_SCAN_OK;
}

static int parent_directory(char path[MAX_PATH])
{
    char *separator;

    separator = strrchr(path, '\\');
    if (separator == NULL) {
        return 0;
    }
    if (separator == path + 2 && path[1] == ':') {
        separator[1] = '\0';
    } else {
        if (separator == path) {
            return 0;
        }
        *separator = '\0';
    }
    return 1;
}

static int add_search_root(char roots[KAV_DATABASE_ROOT_COUNT][MAX_PATH],
                           unsigned int *count, const char *root)
{
    unsigned int index;

    for (index = 0; index < *count; ++index) {
        if (lstrcmpiA(roots[index], root) == 0) {
            return 1;
        }
    }
    if (*count >= KAV_DATABASE_ROOT_COUNT ||
        strlen(root) >= MAX_PATH) {
        return 0;
    }
    lstrcpynA(roots[*count], root, MAX_PATH);
    ++(*count);
    return 1;
}

static void add_search_root_and_parents(
    char roots[KAV_DATABASE_ROOT_COUNT][MAX_PATH], unsigned int *count,
    const char *root)
{
    char candidate[MAX_PATH];
    unsigned int depth;

    lstrcpynA(candidate, root, MAX_PATH);
    for (depth = 0; depth < 3; ++depth) {
        if (!add_search_root(roots, count, candidate) ||
            !parent_directory(candidate)) {
            break;
        }
    }
}

static int collect_search_roots(
    char roots[KAV_DATABASE_ROOT_COUNT][MAX_PATH],
    unsigned int *root_count)
{
    char current_directory[MAX_PATH];
    char executable[MAX_PATH];
    char application_directory[MAX_PATH];
    char *separator;
    DWORD length;
    DWORD error;

    *root_count = 0;
    length = GetCurrentDirectoryA(MAX_PATH, current_directory);
    if (length == 0 || length >= MAX_PATH) {
        error = GetLastError();
        kav_set_database_error("GetCurrentDirectoryA",
                               "could not resolve working directory", error);
    } else {
        add_search_root_and_parents(roots, root_count, current_directory);
    }
    length = GetModuleFileNameA(NULL, executable, MAX_PATH);
    if (length != 0 && length < MAX_PATH) {
        executable[length] = '\0';
        separator = strrchr(executable, '\\');
        if (separator != NULL) {
            *separator = '\0';
            lstrcpynA(application_directory, executable, MAX_PATH);
            add_search_root_and_parents(roots, root_count,
                                        application_directory);
        }
    } else {
        error = GetLastError();
        kav_set_database_error("GetModuleFileNameA",
                               "could not resolve executable directory",
                               error);
    }
    return *root_count != 0;
}

static int search_database_folder(
    char roots[KAV_DATABASE_ROOT_COUNT][MAX_PATH],
    unsigned int root_count, const char *folder,
    const char *const *file_names, unsigned int file_name_count,
    char output[MAX_PATH], int *directory_found, DWORD *last_error)
{
    char directory[MAX_PATH];
    unsigned int root_index;
    unsigned int file_index;
    DWORD attributes;

    *directory_found = 0;
    *last_error = ERROR_PATH_NOT_FOUND;
    for (root_index = 0; root_index < root_count; ++root_index) {
        if (!append_path(directory, roots[root_index], folder)) {
            *last_error = ERROR_BUFFER_OVERFLOW;
            lstrcpynA(output, roots[root_index], MAX_PATH);
            continue;
        }
        attributes = GetFileAttributesA(directory);
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            *last_error = GetLastError();
            if (*last_error != ERROR_FILE_NOT_FOUND &&
                *last_error != ERROR_PATH_NOT_FOUND) {
                kav_set_database_error(directory, "GetFileAttributesA failed",
                                       *last_error);
                return -1;
            }
            lstrcpynA(output, directory, MAX_PATH);
            continue;
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            *last_error = ERROR_DIRECTORY;
            lstrcpynA(output, directory, MAX_PATH);
            kav_set_database_error(directory,
                                   "database path is not a directory",
                                   *last_error);
            return -1;
        }
        *directory_found = 1;
        for (file_index = 0; file_index < file_name_count; ++file_index) {
            if (!append_path(output, directory, file_names[file_index])) {
                *last_error = ERROR_BUFFER_OVERFLOW;
                kav_set_database_error(directory,
                                       "database file path is too long",
                                       *last_error);
                return -1;
            }
            attributes = GetFileAttributesA(output);
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                *last_error = GetLastError();
                if (*last_error != ERROR_FILE_NOT_FOUND &&
                    *last_error != ERROR_PATH_NOT_FOUND) {
                    kav_set_database_error(output,
                                           "GetFileAttributesA failed",
                                           *last_error);
                    return -1;
                }
                continue;
            }
            if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                *last_error = ERROR_DIRECTORY;
                kav_set_database_error(output,
                                       "database file path is a directory",
                                       *last_error);
                return -1;
            }
            return 1;
        }
    }
    return 0;
}

static int find_default_signature_file(char output[MAX_PATH])
{
    static const char *const standard_files[] = {
        "KAVWMINI.DAT", "KAVDOS.DAT"
    };
    char roots[KAV_DATABASE_ROOT_COUNT][MAX_PATH];
    unsigned int root_count;
    int directory_found;
    int result;
    DWORD error;

    output[0] = '\0';
    if (!collect_search_roots(roots, &root_count)) {
        return 0;
    }
    result = search_database_folder(
        roots, root_count, KAV_DATABASE_DIR, standard_files,
        sizeof(standard_files) / sizeof(standard_files[0]), output,
        &directory_found, &error);
    if (result != 0) {
        return result;
    }
    if (output[0] == '\0') {
        lstrcpynA(output, KAV_DATABASE_DIR, MAX_PATH);
    }
    kav_set_database_error(output,
                           directory_found
                               ? "signature database file not found"
                               : "database directory not found",
                           error);
    return 0;
}

int kav_load_default_signatures(KavSignature **signatures,
                                unsigned long *signature_count,
                                char database_date[11])
{
    char database_name[MAX_PATH];

    if (signatures == NULL || signature_count == NULL ||
        database_date == NULL) {
        return KAV_SCAN_ERROR;
    }
    kav_clear_database_error();
    if (find_default_signature_file(database_name) != 1) {
        fprintf(stderr, "%s\n", g_database_error);
        return KAV_SCAN_ERROR;
    }
    return kav_load_signature_file(database_name, signatures,
                                   signature_count, database_date);
}

void kav_free_signatures(KavSignature *signatures)
{
    free(signatures);
}

static int scan_file_signatures(const char *file_name,
                                const KavSignature *signatures,
                                unsigned long signature_count,
                                int *match_count,
                                char *signature_name,
                                unsigned int signature_name_size,
                                KavScanProgressCallback callback,
                                void *context)
{
    HANDLE file;
    unsigned char buffer[KAV_IO_SIZE];
    unsigned int prefix[KAV_SIGNATURE_SIZE];
    unsigned int matched;
    unsigned long index;
    DWORD count;
    DWORD error;
    int found;

    *match_count = 0;
    if (signature_name != NULL && signature_name_size != 0) {
        signature_name[0] = '\0';
    }

    SetLastError(NO_ERROR);
    file = CreateFileA(file_name, GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        fprintf(stderr, "%s: CreateFileA failed (error %lu)\n",
                file_name, (unsigned long)error);
        SetLastError(error);
        return KAV_SCAN_ERROR;
    }

    for (index = 0; index < signature_count; ++index) {
        if (SetFilePointer(file, 0, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER &&
            GetLastError() != NO_ERROR) {
            error = GetLastError();
            fprintf(stderr, "%s: SetFilePointer failed (error %lu)\n",
                    file_name, (unsigned long)error);
            CloseHandle(file);
            SetLastError(error);
            return KAV_SCAN_ERROR;
        }
        kav_build_prefix(&signatures[index], prefix);
        matched = 0;
        found = 0;
        for (;;) {
            if (callback != NULL &&
                callback("Scanne Signaturen...", file_name, 0, 0, 0,
                         (unsigned long)*match_count, context) != 0) {
                CloseHandle(file);
                return KAV_SCAN_CANCELLED;
            }
            if (!ReadFile(file, buffer, sizeof(buffer), &count, NULL)) {
                error = GetLastError();
                fprintf(stderr, "%s: ReadFile failed (error %lu)\n",
                        file_name, (unsigned long)error);
                CloseHandle(file);
                SetLastError(error);
                return KAV_SCAN_ERROR;
            }
            found = kav_match_chunk(&signatures[index], prefix, &matched,
                                    buffer, (unsigned int)count);
            if (found) {
                if (*match_count == 0 && signature_name != NULL &&
                    signature_name_size != 0) {
                    copy_signature_name(signature_name, signature_name_size,
                                        signatures[index].name);
                }
                ++(*match_count);
                break;
            }
            if (count == 0) {
                break;
            }
        }
    }

    CloseHandle(file);
    return KAV_SCAN_OK;
}

int kav_scan_signature_file(const char *file_name,
                            const KavSignature *signatures,
                            unsigned long signature_count,
                            int *match_count, char *signature_name,
                            unsigned int signature_name_size)
{
    if (file_name == NULL || signatures == NULL || signature_count == 0 ||
        match_count == NULL) {
        return KAV_SCAN_ERROR;
    }
    SetLastError(NO_ERROR);
    return scan_file_signatures(file_name, signatures, signature_count,
                                match_count, signature_name,
                                signature_name_size, NULL, NULL);
}

static int tree_progress(KavTreeScanContext *context, int counting,
                         const char *path)
{
    unsigned long current;
    unsigned long total;
    const char *status;

    if (context->callback == NULL) {
        return KAV_SCAN_OK;
    }
    if (counting) {
        current = 0;
        total = 0;
        status = "Zaehle Dateien...";
    } else {
        current = context->files_checked;
        total = context->total_files;
        status = "Scanne Dateien...";
    }
    if (context->callback(status, path, current, total,
                          context->files_checked, context->findings,
                          context->callback_context) != 0) {
        return KAV_SCAN_CANCELLED;
    }
    return KAV_SCAN_OK;
}

static int tree_file_progress(const char *status, const char *file_name,
                              unsigned long current, unsigned long total,
                              unsigned long files_checked,
                              unsigned long matches,
                              void *opaque_context)
{
    KavTreeScanContext *context;

    (void)current;
    (void)total;
    (void)files_checked;
    (void)matches;
    context = (KavTreeScanContext *)opaque_context;
    if (context->callback == NULL) {
        return 0;
    }
    return context->callback(status, file_name, context->files_checked,
                             context->total_files, context->files_checked,
                             context->findings,
                             context->callback_context);
}

static int scan_directory_tree(KavTreeScanContext *context,
                               const char *directory, int counting)
{
    char search_path[MAX_PATH];
    char child_path[MAX_PATH];
    WIN32_FIND_DATAA find_data;
    HANDLE search;
    DWORD find_error;
    int result;

    if (tree_progress(context, counting, directory) == KAV_SCAN_CANCELLED) {
        return KAV_SCAN_CANCELLED;
    }
    if (!append_path(search_path, directory, "*.*")) {
        context->had_errors = 1;
        return KAV_SCAN_OK;
    }
    search = FindFirstFileA(search_path, &find_data);
    if (search == INVALID_HANDLE_VALUE) {
        find_error = GetLastError();
        if (find_error != ERROR_FILE_NOT_FOUND &&
            find_error != ERROR_NO_MORE_FILES) {
            context->had_errors = 1;
        }
        return KAV_SCAN_OK;
    }

    result = KAV_SCAN_OK;
    for (;;) {
        if (tree_progress(context, counting, find_data.cFileName) ==
            KAV_SCAN_CANCELLED) {
            result = KAV_SCAN_CANCELLED;
            break;
        }
        if (strcmp(find_data.cFileName, ".") != 0 &&
            strcmp(find_data.cFileName, "..") != 0 &&
            (find_data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
            if (!append_path(child_path, directory, find_data.cFileName)) {
                context->had_errors = 1;
                if (!counting &&
                    (find_data.dwFileAttributes &
                     FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                    context->files_skipped != 0xffffffffUL) {
                    ++context->files_skipped;
                }
            } else if ((find_data.dwFileAttributes &
                        FILE_ATTRIBUTE_DIRECTORY) != 0) {
                result = scan_directory_tree(context, child_path, counting);
                if (result == KAV_SCAN_CANCELLED) {
                    break;
                }
            } else if (counting) {
                if (context->total_files == 0xffffffffUL) {
                    context->had_errors = 1;
                } else {
                    ++context->total_files;
                }
            } else {
                int file_matches;
                int file_result;
                char signature_name[KAV_MATCH_NAME_SIZE];

                file_matches = 0;
                signature_name[0] = '\0';
                if (context->signatures != NULL) {
                    file_result = scan_file_signatures(
                        child_path, context->signatures,
                        context->signature_count, &file_matches,
                        signature_name, sizeof(signature_name),
                        tree_file_progress, context);
                } else {
                    file_result = kav_scan_file_with_name(
                        child_path, context->database_name, &file_matches,
                        signature_name, sizeof(signature_name),
                        tree_file_progress, context);
                }
                if (file_result == KAV_SCAN_CANCELLED) {
                    result = KAV_SCAN_CANCELLED;
                    break;
                }
                if (context->findings <=
                    0xffffffffUL - (unsigned long)file_matches) {
                    context->findings += (unsigned long)file_matches;
                } else {
                    context->findings = 0xffffffffUL;
                    context->had_errors = 1;
                }
                if (file_matches > 0 &&
                    context->finding_callback != NULL) {
                    context->finding_callback(child_path, signature_name,
                                              context->finding_context);
                }
                if (file_result != KAV_SCAN_OK) {
                    context->had_errors = 1;
                    if (context->files_skipped != 0xffffffffUL) {
                        ++context->files_skipped;
                    }
                } else if (context->files_checked != 0xffffffffUL) {
                    ++context->files_checked;
                } else {
                    context->had_errors = 1;
                }
            }
            if (result == KAV_SCAN_ERROR) {
                context->had_errors = 1;
                result = KAV_SCAN_OK;
            }
        }
        if (!FindNextFileA(search, &find_data)) {
            find_error = GetLastError();
            if (find_error != ERROR_NO_MORE_FILES) {
                context->had_errors = 1;
            }
            break;
        }
    }
    FindClose(search);
    return result;
}

static int has_extension(const char *name, const char *extension)
{
    const char *dot;
    const char *left;
    const char *right;

    dot = strrchr(name, '.');
    if (dot == NULL) {
        return 0;
    }
    left = dot;
    right = extension;
    while (*left != '\0' && *right != '\0') {
        char a;
        char b;

        a = *left;
        b = *right;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
        ++left;
        ++right;
    }
    return (*left == '\0' && *right == '\0');
}

static int scan_database_files(const char *file_name,
                               const char *database_directory,
                               const char *pattern, int is_hdb,
                               unsigned long *database_count,
                               int *match_count,
                               char *signature_name,
                               unsigned int signature_name_size,
                               KavScanProgressCallback callback,
                               void *context)
{
    char search_path[MAX_PATH];
    char database_path[MAX_PATH];
    char file_signature_name[KAV_MATCH_NAME_SIZE];
    WIN32_FIND_DATAA find_data;
    HANDLE search;
    DWORD find_error;
    DWORD scan_error;
    int file_matches;
    int result;

    if (!append_path(search_path, database_directory, pattern)) {
        fprintf(stderr, "%s: database search path is too long\n",
                database_directory);
        return KAV_SCAN_ERROR;
    }
    search = FindFirstFileA(search_path, &find_data);
    if (search == INVALID_HANDLE_VALUE) {
        find_error = GetLastError();
        if (find_error == ERROR_FILE_NOT_FOUND ||
            find_error == ERROR_NO_MORE_FILES) {
            return KAV_SCAN_OK;
        }
        fprintf(stderr, "%s: database enumeration failed (error %lu)\n",
                search_path, (unsigned long)find_error);
        SetLastError(find_error);
        return KAV_SCAN_ERROR;
    }

    result = KAV_SCAN_OK;
    scan_error = NO_ERROR;
    for (;;) {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
            (find_data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
            if (!append_path(database_path, database_directory,
                             find_data.cFileName)) {
                fprintf(stderr, "%s: database path is too long\n",
                        database_directory);
                scan_error = NO_ERROR;
                result = KAV_SCAN_ERROR;
                break;
            }
            file_matches = 0;
            file_signature_name[0] = '\0';
            if (is_hdb) {
                result = kav_scan_hdb_named(
                    file_name, database_path, &file_matches,
                    file_signature_name, sizeof(file_signature_name),
                    callback, context);
            } else {
                result = kav_scan_ndb_named(
                    file_name, database_path, &file_matches,
                    file_signature_name, sizeof(file_signature_name),
                    callback, context);
            }
            if (result != KAV_SCAN_OK) {
                scan_error = GetLastError();
                break;
            }
            if (*match_count == 0 && file_matches != 0 &&
                signature_name != NULL && signature_name_size != 0) {
                copy_signature_name(signature_name, signature_name_size,
                                    file_signature_name);
            }
            if (*match_count > INT_MAX - file_matches) {
                *match_count = INT_MAX;
            } else {
                *match_count += file_matches;
            }
            if (*database_count < 0xffffffffUL) {
                ++(*database_count);
            }
        }
        if (!FindNextFileA(search, &find_data)) {
            find_error = GetLastError();
            if (find_error != ERROR_NO_MORE_FILES) {
                fprintf(stderr,
                        "%s: database enumeration failed (error %lu)\n",
                        search_path, (unsigned long)find_error);
                scan_error = find_error;
                result = KAV_SCAN_ERROR;
            }
            break;
        }
    }
    FindClose(search);
    if (result != KAV_SCAN_OK) {
        SetLastError(scan_error);
    }
    return result;
}

static int scan_clamav_database_directory(
    const char *file_name, const char *database_directory, int *match_count,
    char *signature_name, unsigned int signature_name_size,
    KavScanProgressCallback callback, void *context)
{
    unsigned long database_count;
    int result;

    database_count = 0;
    *match_count = 0;
    result = scan_database_files(file_name, database_directory, "*.hdb", 1,
                                 &database_count, match_count, signature_name,
                                 signature_name_size, callback, context);
    if (result != KAV_SCAN_OK) {
        return result;
    }
    result = scan_database_files(file_name, database_directory, "*.ndb", 0,
                                 &database_count, match_count, signature_name,
                                 signature_name_size, callback, context);
    if (result != KAV_SCAN_OK) {
        return result;
    }
    if (database_count == 0) {
        fprintf(stderr, "%s: no HDB or NDB files found\n",
                database_directory);
        return KAV_SCAN_ERROR;
    }
    return KAV_SCAN_OK;
}

int kav_scan_file(const char *file_name, const char *database_name,
                  int *match_count, KavScanProgressCallback callback,
                  void *context)
{
    return kav_scan_file_with_name(file_name, database_name, match_count,
                                   NULL, 0, callback, context);
}

int kav_scan_file_with_name(const char *file_name, const char *database_name,
                            int *match_count, char *signature_name,
                            unsigned int signature_name_size,
                            KavScanProgressCallback callback, void *context)
{
    DWORD attributes;

    if (database_name == NULL || file_name == NULL || match_count == NULL) {
        return KAV_SCAN_ERROR;
    }
    SetLastError(NO_ERROR);
    *match_count = 0;
    if (signature_name != NULL && signature_name_size != 0) {
        signature_name[0] = '\0';
    }
    if (callback != NULL &&
        callback("Scanne Dateien...", file_name, 0, 0, 0, 0,
                 context) != 0) {
        return KAV_SCAN_CANCELLED;
    }
    attributes = GetFileAttributesA(database_name);
    if (attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return scan_clamav_database_directory(file_name, database_name,
                                             match_count, signature_name,
                                             signature_name_size, callback,
                                             context);
    }
    if (has_extension(database_name, ".hdb")) {
        return kav_scan_hdb_named(file_name, database_name, match_count,
                                  signature_name, signature_name_size,
                                  callback, context);
    }
    if (has_extension(database_name, ".ndb")) {
        return kav_scan_ndb_named(file_name, database_name, match_count,
                                  signature_name, signature_name_size,
                                  callback, context);
    }

    fprintf(stderr, "%s: unsupported database extension (expected .hdb/.ndb)\n",
            database_name);
    return KAV_SCAN_ERROR;
}

static int scan_directory_common(const char *root_path,
                                 const char *database_name,
                                 const KavSignature *signatures,
                                 unsigned long signature_count,
                                 unsigned long *files_checked,
                                 unsigned long *match_count,
                                 unsigned long *files_skipped,
                                 KavScanProgressCallback callback,
                                 void *callback_context,
                                 KavScanFindingCallback finding_callback,
                                 void *finding_context)
{
    KavTreeScanContext context;
    DWORD attributes;
    DWORD database_attributes;
    int result;

    if (files_checked == NULL || match_count == NULL || root_path == NULL) {
        return KAV_SCAN_ERROR;
    }
    *files_checked = 0;
    *match_count = 0;
    if (files_skipped != NULL) {
        *files_skipped = 0;
    }
    if (signatures == NULL) {
        if (database_name == NULL) {
            return KAV_SCAN_ERROR;
        }
        if (!has_extension(database_name, ".hdb") &&
            !has_extension(database_name, ".ndb")) {
            database_attributes = GetFileAttributesA(database_name);
            if (database_attributes == INVALID_FILE_ATTRIBUTES ||
                (database_attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                return KAV_SCAN_ERROR;
            }
        }
    } else if (signature_count == 0) {
        return KAV_SCAN_ERROR;
    }
    attributes = GetFileAttributesA(root_path);
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return KAV_SCAN_ERROR;
    }

    context.database_name = database_name;
    context.signatures = signatures;
    context.signature_count = signature_count;
    context.callback = callback;
    context.callback_context = callback_context;
    context.finding_callback = finding_callback;
    context.finding_context = finding_context;
    context.total_files = 0;
    context.files_checked = 0;
    context.files_skipped = 0;
    context.findings = 0;
    context.had_errors = 0;

    result = scan_directory_tree(&context, root_path, 1);
    if (result == KAV_SCAN_OK) {
        result = scan_directory_tree(&context, root_path, 0);
    }
    *files_checked = context.files_checked;
    *match_count = context.findings;
    if (files_skipped != NULL) {
        *files_skipped = context.files_skipped;
    }
    if (result != KAV_SCAN_OK) {
        return result;
    }
    return context.had_errors ? KAV_SCAN_ERROR : KAV_SCAN_OK;
}

int kav_scan_directory(const char *root_path, const char *database_name,
                       unsigned long *files_checked,
                       unsigned long *match_count,
                       KavScanProgressCallback callback, void *callback_context)
{
    return scan_directory_common(root_path, database_name, NULL, 0,
                                 files_checked, match_count, NULL, callback,
                                 callback_context, NULL, NULL);
}

int kav_scan_directory_ex(const char *root_path, const char *database_name,
                          unsigned long *files_checked,
                          unsigned long *match_count,
                          unsigned long *files_skipped,
                          KavScanProgressCallback callback,
                          void *callback_context,
                          KavScanFindingCallback finding_callback,
                          void *finding_context)
{
    return scan_directory_common(root_path, database_name, NULL, 0,
                                 files_checked, match_count, files_skipped,
                                 callback, callback_context, finding_callback,
                                 finding_context);
}

int kav_scan_signature_directory(const char *root_path,
                                 const KavSignature *signatures,
                                 unsigned long signature_count,
                                 unsigned long *files_checked,
                                 unsigned long *match_count,
                                 KavScanProgressCallback callback,
                                 void *callback_context)
{
    return scan_directory_common(root_path, NULL, signatures,
                                 signature_count, files_checked, match_count,
                                 NULL, callback, callback_context, NULL, NULL);
}

int kav_scan_signature_directory_ex(
    const char *root_path, const KavSignature *signatures,
    unsigned long signature_count, unsigned long *files_checked,
    unsigned long *match_count, unsigned long *files_skipped,
    KavScanProgressCallback callback, void *callback_context,
    KavScanFindingCallback finding_callback, void *finding_context)
{
    return scan_directory_common(root_path, NULL, signatures,
                                 signature_count, files_checked, match_count,
                                 files_skipped, callback, callback_context,
                                 finding_callback, finding_context);
}
