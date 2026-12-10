#include <string.h>
#include <windows.h>
#include "kav.h"
#include "crash.h"

#define KAV_SEARCH_ROOT_COUNT 6

static int append_path(char output[MAX_PATH], const char *parent,
                       const char *name)
{
    size_t parent_length;
    size_t name_length;
    size_t separator_length;

    if (output == NULL || parent == NULL || name == NULL) {
        return 0;
    }
    parent_length = strlen(parent);
    name_length = strlen(name);
    separator_length = parent_length != 0 &&
                       parent[parent_length - 1] != '\\' &&
                       parent[parent_length - 1] != '/' ? 1U : 0U;
    if (parent_length + separator_length + name_length >= MAX_PATH) {
        return 0;
    }
    memcpy(output, parent, parent_length);
    if (separator_length != 0) {
        output[parent_length++] = '\\';
    }
    memcpy(output + parent_length, name, name_length + 1U);
    return 1;
}

static int parent_directory(char path[MAX_PATH])
{
    char *separator;

    if (path == NULL) {
        return 0;
    }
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

static void add_search_roots(char roots[KAV_SEARCH_ROOT_COUNT][MAX_PATH],
                             unsigned int *root_count, const char *base)
{
    char candidate[MAX_PATH];
    unsigned int depth;
    unsigned int index;
    int duplicate;

    if (roots == NULL || root_count == NULL || base == NULL || base[0] == '\0') {
        return;
    }
    lstrcpynA(candidate, base, MAX_PATH);
    for (depth = 0; depth < 3; ++depth) {
        duplicate = 0;
        for (index = 0; index < *root_count; ++index) {
            if (lstrcmpiA(roots[index], candidate) == 0) {
                duplicate = 1;
                break;
            }
        }
        if (!duplicate && *root_count < KAV_SEARCH_ROOT_COUNT) {
            lstrcpynA(roots[*root_count], candidate, MAX_PATH);
            ++(*root_count);
        }
        if (!parent_directory(candidate)) {
            break;
        }
    }
}

static int extended_directory(const char *parent,
                              char database_name[MAX_PATH])
{
    DWORD attributes;
    char database_directory[MAX_PATH];
    char database_file[MAX_PATH];
    int has_hdb;
    int has_ndb;

    if (!append_path(database_directory, parent, KAV_DATABASE_DIR)) {
        return 0;
    }
    attributes = GetFileAttributesA(database_directory);
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return 0;
    }
    has_hdb = append_path(database_file, database_directory, "KAVEXT.HDB") &&
              GetFileAttributesA(database_file) != INVALID_FILE_ATTRIBUTES;
    has_ndb = append_path(database_file, database_directory, "KAVEXT.NDB") &&
              GetFileAttributesA(database_file) != INVALID_FILE_ATTRIBUTES;
    if (!has_hdb && !has_ndb) {
        return 0;
    }
    lstrcpynA(database_name, database_directory, MAX_PATH);
    return 1;
}

static int select_extended_database(char database_name[MAX_PATH])
{
    char roots[KAV_SEARCH_ROOT_COUNT][MAX_PATH];
    char current_directory[MAX_PATH];
    char executable[MAX_PATH];
    char application_directory[MAX_PATH];
    char *separator;
    DWORD length;
    unsigned int root_count;
    unsigned int index;

    crash_set_step("select_extended_db");
    root_count = 0;
    length = GetModuleFileNameA(NULL, executable, MAX_PATH);
    if (length != 0 && length < MAX_PATH) {
        executable[length] = '\0';
        separator = strrchr(executable, '\\');
        if (separator != NULL) {
            *separator = '\0';
            lstrcpynA(application_directory, executable, MAX_PATH);
            add_search_roots(roots, &root_count, application_directory);
        }
    }
    length = GetCurrentDirectoryA(MAX_PATH, current_directory);
    if (length != 0 && length < MAX_PATH) {
        add_search_roots(roots, &root_count, current_directory);
    }
    for (index = 0; index < root_count; ++index) {
        if (extended_directory(roots[index], database_name)) {
            crash_log("KAVWIN", "Extended DB selected: %s", database_name);
            return 1;
        }
    }
    return 0;
}

static int parse_database_argument(const char *command_line,
                                   char database_name[MAX_PATH])
{
    const char *cursor;
    const char *start;
    size_t length;
    int quoted;

    database_name[0] = '\0';
    cursor = command_line;
    if (cursor == NULL) {
        return 1;
    }
    while (*cursor == ' ' || *cursor == '\t') {
        ++cursor;
    }
    if (*cursor == '\0') {
        return 1;
    }
    quoted = *cursor == '"';
    if (quoted) {
        start = ++cursor;
        while (*cursor != '\0' && *cursor != '"') {
            ++cursor;
        }
        if (*cursor != '"') {
            return 0;
        }
        length = (size_t)(cursor - start);
        ++cursor;
    } else {
        start = cursor;
        while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
            ++cursor;
        }
        length = (size_t)(cursor - start);
    }
    while (*cursor == ' ' || *cursor == '\t') {
        ++cursor;
    }
    if (*cursor != '\0' || length == 0 || length >= MAX_PATH) {
        return 0;
    }
    memcpy(database_name, start, length);
    database_name[length] = '\0';
    return 1;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous_instance,
                   LPSTR command_line, int show_command)
{
    char database_name[MAX_PATH];
    int result;

    (void)previous_instance;

    crash_log_init("KAVWIN");
    crash_set_step("init");
    crash_install_handler();
    crash_log("KAVWIN", "KAVWIN starting");

    CoInitialize(NULL);

    crash_set_step("parse_args");
    if (!parse_database_argument(command_line, database_name)) {
        crash_log("KAVWIN", "Invalid command line arguments");
        CoUninitialize();
        MessageBoxA(NULL, "Aufruf: KAVWIN [Signaturdatenbank]",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        return 1;
    }
    if (database_name[0] == '\0') {
        select_extended_database(database_name);
    }
    crash_set_step("kav_ui_run");
    crash_log("KAVWIN", "Entering kav_ui_run (db=%s)",
              database_name[0] == '\0' ? "<default>" : database_name);
    result = kav_ui_run(instance, show_command,
                        database_name[0] == '\0' ? NULL : database_name);
    crash_set_step("shutdown");
    crash_log("KAVWIN", "kav_ui_run exited with %d", result);
    CoUninitialize();
    return result;
}
