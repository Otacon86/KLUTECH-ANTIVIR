#include <string.h>
#include <stddef.h>
#include <windows.h>
#include <shellapi.h>
#include "kav.h"
#include "crash.h"
#include "kavres.h"

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
#define FILE_ATTRIBUTE_REPARSE_POINT 0x00000400UL
#endif

#define KAVAUTO_CLASS "KAVAUTOHiddenWindow"
#define KAVAUTO_SPLASH_CLASS "KAVAUTOSplashWindow"
#define KAVAUTO_TRAY_ID 1
#define KAVAUTO_TRAY_MESSAGE (WM_USER + 101)
#define KAVAUTO_MAX_PATHS 8
#define KAVAUTO_MAX_FILE_SIZE (4UL * 1024UL * 1024UL)
#define KAVAUTO_MAX_SCAN_DEPTH 32U
#define KAVAUTO_MENU_TOGGLE 2001
#define KAVAUTO_MENU_START_KAV 2002
#define KAVAUTO_MENU_EXIT 2003

static HWND g_window;
static HWND g_splash;
static HWND g_splash_label;
static HINSTANCE g_instance;
static NOTIFYICONDATAA g_tray;
static char g_paths[KAVAUTO_MAX_PATHS][MAX_PATH];
static HANDLE g_notifications[KAVAUTO_MAX_PATHS];
static unsigned int g_path_count;
static unsigned int g_notification_count;
static KavSignature *g_signatures;
static unsigned long g_signature_count;
static char g_database_dir[MAX_PATH];
static int g_extended_database;
static int g_startup_phase;
static int g_monitoring;
static int g_quitting;
static int g_shutting_down;
static int g_resume_monitoring;

static LRESULT CALLBACK kavauto_window_proc(HWND window, UINT message,
                                             WPARAM wparam, LPARAM lparam);

static int pump_messages(void)
{
    MSG message;

    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            g_quitting = 1;
            return 1;
        }
        TranslateMessage(&message);
        DispatchMessageA(&message);
        if (g_shutting_down || g_quitting) {
            return 1;
        }
    }
    return g_shutting_down || g_quitting;
}

static void show_startup_status(const char *text)
{
    HFONT font;

    if (!g_startup_phase || text == NULL || text[0] == '\0') {
        return;
    }
    if (g_splash == NULL) {
        WNDCLASSA wc;
        int screen_w;
        int screen_h;
        int win_w;
        int win_h;

        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = g_instance;
        wc.hIcon = LoadIconA(g_instance, MAKEINTRESOURCEA(IDI_KAVAUTO));
        wc.hCursor = LoadCursorA(NULL, IDC_APPSTARTING);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = KAVAUTO_SPLASH_CLASS;
        (void)RegisterClassA(&wc);

        win_w = 300;
        win_h = 74;
        screen_w = GetSystemMetrics(SM_CXSCREEN);
        screen_h = GetSystemMetrics(SM_CYSCREEN);
        g_splash = CreateWindowExA(
            WS_EX_TOPMOST, KAVAUTO_SPLASH_CLASS,
            "Klutech Antivir 2027 " KAV_VERSION,
            WS_POPUP | WS_CAPTION | WS_VISIBLE,
            (screen_w - win_w) / 2, (screen_h - win_h) / 2,
            win_w, win_h, NULL, NULL, g_instance, NULL);
        if (g_splash != NULL) {
            g_splash_label = CreateWindowExA(
                0, "STATIC", text,
                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                14, 20, win_w - 28, 30,
                g_splash, NULL, g_instance, NULL);
            font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            if (g_splash_label != NULL && font != NULL) {
                SendMessageA(g_splash_label, WM_SETFONT,
                             (WPARAM)font, TRUE);
            }
        }
    } else if (g_splash_label != NULL && IsWindow(g_splash_label)) {
        SetWindowTextA(g_splash_label, text);
    }
    if (g_splash != NULL && IsWindow(g_splash)) {
        ShowWindow(g_splash, SW_SHOW);
        UpdateWindow(g_splash);
    }
    (void)pump_messages();
}

static void close_startup_status(void)
{
    g_startup_phase = 0;
    if (g_splash != NULL) {
        if (IsWindow(g_splash)) {
            ShowWindow(g_splash, SW_HIDE);
            DestroyWindow(g_splash);
        }
        g_splash = NULL;
    }
    g_splash_label = NULL;
    (void)pump_messages();
}

static int startup_progress(const char *status, const char *file_name,
                            unsigned long current, unsigned long total,
                            unsigned long files_checked,
                            unsigned long matches, void *context)
{
    (void)file_name;
    (void)current;
    (void)total;
    (void)files_checked;
    (void)matches;
    (void)context;
    if (g_startup_phase && status != NULL && status[0] != '\0') {
        show_startup_status(status);
    }
    return pump_messages();
}

static int background_progress(const char *status, const char *file_name,
                               unsigned long current, unsigned long total,
                               unsigned long files_checked,
                               unsigned long matches, void *context)
{
    (void)status;
    (void)file_name;
    (void)current;
    (void)total;
    (void)files_checked;
    (void)matches;
    (void)context;
    return pump_messages();
}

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
    separator_length = 0;
    if (parent_length != 0 && parent[parent_length - 1] != '\\' &&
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

static int application_directory(char directory[MAX_PATH])
{
    char executable[MAX_PATH];
    char *separator;
    DWORD length;

    length = GetModuleFileNameA(NULL, executable, sizeof(executable));
    if (length == 0 || length >= sizeof(executable)) {
        kav_set_database_error("GetModuleFileNameA",
                               "could not resolve executable path",
                               GetLastError());
        return 0;
    }
    executable[length] = '\0';
    separator = strrchr(executable, '\\');
    if (separator == NULL) {
        kav_set_database_error(executable, "executable path is invalid",
                               ERROR_INVALID_NAME);
        return 0;
    }
    if (separator == executable + 2 && executable[1] == ':') {
        separator[1] = '\0';
    } else {
        *separator = '\0';
    }
    lstrcpynA(directory, executable, MAX_PATH);
    return 1;
}

static int application_path(const char *name, char path[MAX_PATH])
{
    char directory[MAX_PATH];

    if (!application_directory(directory)) {
        return 0;
    }
    if (!append_path(path, directory, name)) {
        kav_set_database_error(directory, "application path is too long",
                               ERROR_BUFFER_OVERFLOW);
        return 0;
    }
    return 1;
}

static int normalize_path(const char *source, char path[MAX_PATH])
{
    DWORD length;

    length = GetFullPathNameA(source, MAX_PATH, path, NULL);
    if (length == 0 || length >= MAX_PATH) {
        kav_set_database_error(source, "GetFullPathNameA failed",
                               GetLastError());
        return 0;
    }
    while (length > 3 &&
           (path[length - 1] == '\\' || path[length - 1] == '/')) {
        path[--length] = '\0';
    }
    return 1;
}

static int configured_path(const char *source, char path[MAX_PATH])
{
    char directory[MAX_PATH];
    char combined[MAX_PATH];

    if (source == NULL || source[0] == '\0') {
        kav_set_database_error(source, "empty path", ERROR_INVALID_NAME);
        return 0;
    }
    if (source[0] == '\\' || source[0] == '/' || source[1] == ':') {
        return normalize_path(source, path);
    }
    if (!application_directory(directory) ||
        !append_path(combined, directory, source)) {
        return 0;
    }
    return normalize_path(combined, path);
}

static int missing_path_error(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int check_database_directory(const char *parent, const char *name,
                                    char path[MAX_PATH], DWORD *error)
{
    char candidate[MAX_PATH];
    DWORD attributes;

    if (!append_path(candidate, parent, name)) {
        *error = ERROR_BUFFER_OVERFLOW;
        lstrcpynA(path, parent, MAX_PATH);
        return -1;
    }
    attributes = GetFileAttributesA(candidate);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        *error = GetLastError();
        lstrcpynA(path, candidate, MAX_PATH);
        return missing_path_error(*error) ? 0 : -1;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        *error = ERROR_DIRECTORY;
        lstrcpynA(path, candidate, MAX_PATH);
        return -1;
    }
    lstrcpynA(path, candidate, MAX_PATH);
    *error = NO_ERROR;
    return 1;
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

static int has_database_directory(const char *parent, char path[MAX_PATH],
                                  DWORD *error)
{
    return check_database_directory(parent, KAV_DATABASE_DIR, path, error);
}

static int select_database_working_directory(void)
{
    char application_dir[MAX_PATH];
    char candidate[MAX_PATH];
    char database_path[MAX_PATH];
    unsigned int depth;
    DWORD error;
    int result;

    crash_set_step("select_db_dir");
    g_database_dir[0] = '\0';
    if (!application_directory(application_dir)) {
        error = GetLastError();
        kav_set_database_error("GetModuleFileNameA",
                               "could not resolve executable directory",
                               error);
        return 0;
    }
    lstrcpynA(candidate, application_dir, MAX_PATH);
    for (depth = 0; depth < 3; ++depth) {
        result = has_database_directory(candidate, database_path, &error);
        if (result == 1) {
            if (SetCurrentDirectoryA(candidate)) {
                lstrcpynA(g_database_dir, database_path,
                          sizeof(g_database_dir));
                return 1;
            }
            error = GetLastError();
            kav_set_database_error(candidate, "SetCurrentDirectoryA failed",
                                   error);
            return 0;
        }
        if (result < 0) {
            kav_set_database_error(database_path,
                                   "GetFileAttributesA failed", error);
            return 0;
        }
        if (!parent_directory(candidate)) {
            break;
        }
    }
    result = has_database_directory("", database_path, &error);
    if (result == 1) {
        lstrcpynA(g_database_dir, database_path, sizeof(g_database_dir));
        return 1;
    }
    if (result < 0) {
        kav_set_database_error(database_path, "GetFileAttributesA failed",
                               error);
        return 0;
    }
    if (!append_path(candidate, application_dir, KAV_DATABASE_DIR)) {
        lstrcpynA(candidate, application_dir, MAX_PATH);
        error = ERROR_BUFFER_OVERFLOW;
    } else {
        error = ERROR_PATH_NOT_FOUND;
    }
    kav_set_database_error(candidate, "database directory not found", error);
    return 0;
}

static int same_text(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        char a;
        char b;

        a = *left++;
        b = *right++;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return *left == '\0' && *right == '\0';
}

static int eligible_extension(const char *name)
{
    const char *dot;

    if (name == NULL) {
        return 0;
    }
    dot = strrchr(name, '.');
    if (dot == NULL) {
        return 0;
    }
    return same_text(dot, ".EXE") || same_text(dot, ".COM") ||
           same_text(dot, ".SCR") || same_text(dot, ".BAT") ||
           same_text(dot, ".PIF") || same_text(dot, ".VBS") ||
           same_text(dot, ".DLL");
}

static int set_default_paths(char defaults[KAVAUTO_MAX_PATHS][MAX_PATH])
{
    DWORD length;

    memset(defaults, 0, sizeof(char) * KAVAUTO_MAX_PATHS * MAX_PATH);
    length = GetWindowsDirectoryA(defaults[0], MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return 0;
    }
    if (!append_path(defaults[1], defaults[0], "SYSTEM")) {
        return 0;
    }
    if (!append_path(defaults[3], defaults[0], "DESKTOP")) {
        return 0;
    }
    length = GetTempPathA(MAX_PATH, defaults[2]);
    if (length == 0 || length >= MAX_PATH) {
        return 0;
    }
    if (length > 3 && defaults[2][length - 1] == '\\') {
        defaults[2][length - 1] = '\0';
    }
    return 1;
}

static void report_debug_message(const char *message)
{
    if (message == NULL) {
        return;
    }
    OutputDebugStringA("KAVAUTO: ");
    OutputDebugStringA(message);
    OutputDebugStringA("\r\n");
    crash_log("KAVAUTO", "%s", message);
}

static int load_watch_paths(const char *ini_path)
{
    char defaults[KAVAUTO_MAX_PATHS][MAX_PATH];
    char key[16];
    char configured[MAX_PATH];
    char normalized[MAX_PATH];
    char message[MAX_PATH + 128];
    DWORD attributes;
    DWORD error;
    unsigned int index;
    unsigned int existing;
    DWORD length;
    int already_covered;

    crash_set_step("load_watch_paths");
    if (!set_default_paths(defaults)) {
        report_debug_message("Windows- oder Temp-Pfad konnte nicht ermittelt "
                             "werden.");
        return 0;
    }
    g_path_count = 0;
    for (index = 0; index < KAVAUTO_MAX_PATHS; ++index) {
        wsprintfA(key, "Path%u", index + 1);
        length = GetPrivateProfileStringA(
            "Paths", key, defaults[index], configured, sizeof(configured),
            ini_path);
        if (length >= sizeof(configured) - 1) {
            report_debug_message("Ein Pfad in KAVAUTO.INI ist zu lang.");
            return 0;
        }
        if (configured[0] == '\0') {
            continue;
        }
        if (!configured_path(configured, normalized)) {
            report_debug_message("Ein Pfad in KAVAUTO.INI ist ungueltig oder "
                                 "zu lang.");
            continue;
        }
        attributes = GetFileAttributesA(normalized);
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = GetLastError();
            if (missing_path_error(error)) {
                continue;
            }
            wsprintfA(message,
                      "Ueberwachter Ordner '%s' konnte nicht geprueft "
                      "werden (GetLastError=%lu).",
                      normalized, (unsigned long)error);
            report_debug_message(message);
            return 0;
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            wsprintfA(message,
                      "Ueberwachter Ordner fehlt oder ist ungueltig: %s",
                      normalized);
            report_debug_message(message);
            return 0;
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            wsprintfA(message, "Ueberwachter Ordner darf kein Verweis sein: "
                      "%s", normalized);
            report_debug_message(message);
            return 0;
        }
        already_covered = 0;
        for (existing = 0; existing < g_path_count; ++existing) {
            if (same_text(g_paths[existing], normalized)) {
                already_covered = 1;
                break;
            }
        }
        if (already_covered) {
            continue;
        }
        lstrcpynA(g_paths[g_path_count], normalized, MAX_PATH);
        ++g_path_count;
    }
    if (g_path_count == 0) {
        report_debug_message("Keiner der Ueberwachungspfade ist vorhanden.");
        return 0;
    }
    crash_log("KAVAUTO", "Watch paths loaded: %u", g_path_count);
    return 1;
}

static int contains_database_file(const char *directory, const char *pattern)
{
    char search_path[MAX_PATH];
    WIN32_FIND_DATAA find_data;
    HANDLE search;
    DWORD error;
    int found;

    if (!append_path(search_path, directory, pattern)) {
        kav_set_database_error(directory, "database pattern path too long",
                               ERROR_BUFFER_OVERFLOW);
        return -1;
    }
    search = FindFirstFileA(search_path, &find_data);
    if (search == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES) {
            return 0;
        }
        kav_set_database_error(search_path, "FindFirstFileA failed", error);
        return -1;
    }
    found = 0;
    do {
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            found = 1;
            break;
        }
        if (!FindNextFileA(search, &find_data)) {
            error = GetLastError();
            if (error != ERROR_NO_MORE_FILES) {
                kav_set_database_error(search_path, "FindNextFileA failed",
                                       error);
                found = -1;
            }
            break;
        }
    } while (1);
    FindClose(search);
    return found;
}

static int load_database(void)
{
    int has_hdb;
    int has_ndb;
    char database_date[11];
    char error_message[MAX_PATH + 200];
    const char *database_error;
    unsigned long signature_count;

    crash_set_step("load_database");
    show_startup_status("Wird geladen...");
    database_date[0] = '\0';
    if (g_database_dir[0] == '\0' &&
        !application_path(KAV_DATABASE_DIR, g_database_dir)) {
        database_error = kav_get_database_error();
        if (database_error != NULL) {
            lstrcpynA(error_message, database_error, sizeof(error_message));
            report_debug_message(error_message);
            close_startup_status();
            MessageBoxA(NULL, error_message, KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
        }
        return 0;
    }
    has_hdb = contains_database_file(g_database_dir, "KAVEXT.HDB");
    has_ndb = contains_database_file(g_database_dir, "KAVEXT.NDB");
    if (has_hdb < 0 || has_ndb < 0) {
        database_error = kav_get_database_error();
        if (database_error != NULL) {
            lstrcpynA(error_message, database_error, sizeof(error_message));
            report_debug_message(error_message);
            close_startup_status();
            MessageBoxA(NULL, error_message, KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
        }
        return 0;
    }
    if (has_hdb || has_ndb) {
        signature_count = 0;
        show_startup_status("Lade KAVEXT...");
        if (kav_count_clamav_signatures(g_database_dir, &signature_count,
                                        startup_progress,
                                        NULL) != KAV_SCAN_OK) {
            database_error = kav_get_database_error();
            if (database_error != NULL) {
                lstrcpynA(error_message, database_error, sizeof(error_message));
                report_debug_message(error_message);
                close_startup_status();
                MessageBoxA(NULL, error_message, KAV_APP_NAME,
                            MB_OK | MB_ICONERROR);
            }
            return 0;
        }
        g_extended_database = 1;
        crash_log("KAVAUTO", "Extended DB loaded (%lu sigs)", signature_count);
        return 1;
    }
    if (kav_load_default_signatures(&g_signatures, &g_signature_count,
                                    database_date) != KAV_SCAN_OK) {
        database_error = kav_get_database_error();
        if (database_error != NULL) {
            lstrcpynA(error_message, database_error, sizeof(error_message));
            report_debug_message(error_message);
            close_startup_status();
            MessageBoxA(NULL, error_message, KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
        }
        return 0;
    }
    crash_log("KAVAUTO", "Default DB loaded (%lu sigs, date=%s)",
              g_signature_count, database_date);
    return 1;
}

static void stop_notifications(void)
{
    unsigned int index;

    for (index = 0; index < g_notification_count; ++index) {
        if (g_notifications[index] != NULL &&
            g_notifications[index] != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(g_notifications[index]);
        }
        g_notifications[index] = NULL;
    }
    g_notification_count = 0;
    g_monitoring = 0;
}

static int start_notifications(void)
{
    unsigned int index;
    HANDLE notification;
    DWORD attributes;
    DWORD error;
    char message[MAX_PATH + 128];

    crash_set_step("start_notifications");
    stop_notifications();
    for (index = 0; index < g_path_count; ++index) {
        attributes = GetFileAttributesA(g_paths[index]);
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = GetLastError();
            if (missing_path_error(error)) {
                continue;
            }
            wsprintfA(message,
                      "Ueberwachter Ordner '%s' konnte nicht geprueft "
                      "werden (GetLastError=%lu).",
                      g_paths[index], (unsigned long)error);
            report_debug_message(message);
            stop_notifications();
            return 0;
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            wsprintfA(message, "Ueberwachter Pfad ist kein Ordner: %s",
                      g_paths[index]);
            report_debug_message(message);
            stop_notifications();
            return 0;
        }
        notification = FindFirstChangeNotificationA(
            g_paths[index], FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
            FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (notification == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            if (missing_path_error(error)) {
                continue;
            }
            wsprintfA(message,
                      "Aenderungsbenachrichtigung fuer '%s' konnte nicht "
                      "gestartet werden (GetLastError=%lu).",
                      g_paths[index], (unsigned long)error);
            report_debug_message(message);
            stop_notifications();
            return 0;
        }
        if (g_notification_count != index) {
            lstrcpynA(g_paths[g_notification_count], g_paths[index], MAX_PATH);
        }
        g_notifications[g_notification_count++] = notification;
    }
    g_path_count = g_notification_count;
    if (g_path_count == 0) {
        report_debug_message("Keiner der Ueberwachungspfade ist vorhanden.");
        return 0;
    }
    g_monitoring = 1;
    crash_log("KAVAUTO", "Monitoring active on %u path(s)", g_path_count);
    return 1;
}

static void report_scan_error(const char *path)
{
    char message[MAX_PATH + 96];

    wsprintfA(message, "Datei oder Ordner konnte nicht geprueft werden: %s",
              path == NULL ? "(null)" : path);
    report_debug_message(message);
}

static void handle_finding(const char *path, const char *signature_name)
{
    char message[MAX_PATH + KAV_MATCH_NAME_SIZE + 128];
    char renamed_path[MAX_PATH];
    const char *base_name;
    const char *forward_slash;
    const char *dot;
    const char *safe_sig;
    int answer;
    size_t prefix_length;

    if (path == NULL || path[0] == '\0') {
        return;
    }
    crash_set_step("handle_finding");
    safe_sig = (signature_name != NULL && signature_name[0] != '\0')
                   ? signature_name : "unbekannt";
    crash_log("KAVAUTO", "Finding: %s [%s]", path, safe_sig);

    wsprintfA(message,
              "Bedrohung erkannt:\n%s\nSignatur: %s\n\n"
              "Ja: in .VIR umbenennen\nNein: Datei loeschen\n"
              "Abbrechen: Datei belassen",
              path, safe_sig);
    answer = MessageBoxA(g_window, message, KAV_APP_NAME,
                         MB_YESNOCANCEL | MB_SYSTEMMODAL | MB_ICONWARNING);
    if (g_shutting_down || g_quitting) {
        return;
    }
    if (answer == IDYES) {
        base_name = strrchr(path, '\\');
        forward_slash = strrchr(path, '/');
        if (forward_slash != NULL &&
            (base_name == NULL || forward_slash > base_name)) {
            base_name = forward_slash;
        }
        base_name = base_name == NULL ? path : base_name + 1;
        dot = strrchr(base_name, '.');
        if (dot == NULL || dot == base_name) {
            report_scan_error(path);
            return;
        }
        prefix_length = (size_t)(dot - path);
        if (prefix_length + 5U > sizeof(renamed_path)) {
            report_scan_error(path);
            return;
        }
        memcpy(renamed_path, path, prefix_length);
        memcpy(renamed_path + prefix_length, ".VIR", 5);
        if (!MoveFileA(path, renamed_path)) {
            report_debug_message("Datei konnte nicht umbenannt werden.");
        }
    } else if (answer == IDNO) {
        if (!DeleteFileA(path)) {
            report_debug_message("Datei konnte nicht geloescht werden.");
        }
    }
}

static void remember_first_error(char first_error[MAX_PATH],
                                 const char *path)
{
    if (first_error[0] == '\0' && path != NULL) {
        lstrcpynA(first_error, path, MAX_PATH);
    }
}

static void scan_directory(const char *directory,
                           char first_error[MAX_PATH],
                           unsigned int depth)
{
    char search_path[MAX_PATH];
    char file_path[MAX_PATH];
    char signature_name[KAV_MATCH_NAME_SIZE];
    WIN32_FIND_DATAA find_data;
    HANDLE search;
    DWORD error;

    if (directory == NULL || directory[0] == '\0') {
        return;
    }
    if (depth >= KAVAUTO_MAX_SCAN_DEPTH) {
        remember_first_error(first_error, directory);
        return;
    }

    if (pump_messages()) {
        return;
    }
    if (!append_path(search_path, directory, "*.*")) {
        remember_first_error(first_error, directory);
        return;
    }
    search = FindFirstFileA(search_path, &find_data);
    if (search == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_NO_MORE_FILES) {
            remember_first_error(first_error, directory);
        }
        return;
    }
    do {
        if (pump_messages()) {
            break;
        }
        if (strcmp(find_data.cFileName, ".") == 0 ||
            strcmp(find_data.cFileName, "..") == 0 ||
            (find_data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        if (!append_path(file_path, directory, find_data.cFileName)) {
            remember_first_error(first_error, directory);
            continue;
        }
        if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            scan_directory(file_path, first_error, depth + 1U);
        } else if (eligible_extension(find_data.cFileName) &&
                   find_data.nFileSizeHigh == 0 &&
                   find_data.nFileSizeLow <= KAVAUTO_MAX_FILE_SIZE) {
            int matches;
            int result;
            DWORD scan_error;

            matches = 0;
            signature_name[0] = '\0';
            SetLastError(NO_ERROR);
            if (g_extended_database) {
                result = kav_scan_file_with_name(
                    file_path, g_database_dir, &matches, signature_name,
                    sizeof(signature_name), background_progress, NULL);
            } else {
                result = kav_scan_signature_file(
                    file_path, g_signatures, g_signature_count, &matches,
                    signature_name, sizeof(signature_name));
            }
            if (g_shutting_down || g_quitting) {
                break;
            }
            if (result != KAV_SCAN_OK) {
                scan_error = GetLastError();
                if (scan_error != ERROR_SHARING_VIOLATION &&
                    scan_error != ERROR_ACCESS_DENIED) {
                    remember_first_error(first_error, file_path);
                }
            } else if (matches != 0) {
                handle_finding(file_path, signature_name);
            }
        }
    } while (FindNextFileA(search, &find_data));
    if (!g_shutting_down && !g_quitting) {
        error = GetLastError();
        if (error != ERROR_NO_MORE_FILES) {
            remember_first_error(first_error, directory);
        }
    }
    FindClose(search);
}

static void scan_watched_path(const char *path)
{
    char first_error[MAX_PATH];
    char message[MAX_PATH + 96];

    if (path == NULL || path[0] == '\0') {
        return;
    }
    crash_set_step("scan_watched_path");
    first_error[0] = '\0';
    scan_directory(path, first_error, 0U);
    if (first_error[0] != '\0') {
        wsprintfA(message, "Datei oder Ordner uebersprungen: %s",
                  first_error);
        report_debug_message(message);
    }
}

static int add_tray_icon(HWND window)
{
    HICON icon;
    int added;

    crash_set_step("add_tray_icon");
    memset(&g_tray, 0, sizeof(g_tray));
    icon = (HICON)LoadImageA(
        g_instance, MAKEINTRESOURCEA(IDI_KAVAUTO), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR | LR_SHARED);
    if (icon == NULL) {
        crash_log("KAVAUTO", "LoadImageA failed for IDI_KAVAUTO (err=%lu)",
                  (unsigned long)GetLastError());
        return 0;
    }
    g_tray.cbSize = (DWORD)(offsetof(NOTIFYICONDATAA, szTip) + 64U);
    g_tray.hWnd = window;
    g_tray.uID = KAVAUTO_TRAY_ID;
    g_tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_tray.uCallbackMessage = KAVAUTO_TRAY_MESSAGE;
    g_tray.hIcon = icon;
    lstrcpynA(g_tray.szTip, "KAVAUTO " KAV_VERSION, sizeof(g_tray.szTip));
    added = Shell_NotifyIconA(NIM_ADD, &g_tray) != 0;
    crash_log("KAVAUTO", "Tray icon hwnd=%p hicon=%p added=%d",
              (void *)window, (void *)icon, added);
    return added;
}

static void show_context_menu(HWND window)
{
    HMENU menu;
    POINT cursor;
    UINT command;

    crash_set_step("context_menu");
    menu = CreatePopupMenu();
    if (menu == NULL) {
        report_debug_message("Kontextmenue konnte nicht erstellt werden.");
        return;
    }
    if (!AppendMenuA(menu, MF_STRING, KAVAUTO_MENU_TOGGLE,
                     g_monitoring ? "Ueberwachung pausieren"
                                  : "Ueberwachung aktivieren") ||
        !AppendMenuA(menu, MF_STRING, KAVAUTO_MENU_START_KAV,
                     "KAVWIN.exe starten") ||
        !AppendMenuA(menu, MF_SEPARATOR, 0, NULL) ||
        !AppendMenuA(menu, MF_STRING, KAVAUTO_MENU_EXIT, "Beenden")) {
        DestroyMenu(menu);
        report_debug_message("Kontextmenue konnte nicht befuellt werden.");
        return;
    }
    GetCursorPos(&cursor);
    SetForegroundWindow(window);
    command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD,
                             cursor.x, cursor.y, 0, window, NULL);
    DestroyMenu(menu);
    if (g_shutting_down || g_quitting) {
        return;
    }
    PostMessageA(window, WM_NULL, 0, 0);
    if (command == KAVAUTO_MENU_TOGGLE) {
        if (g_monitoring) {
            stop_notifications();
        } else if (start_notifications()) {
            unsigned int index;

            for (index = 0; index < g_path_count; ++index) {
                scan_watched_path(g_paths[index]);
            }
        }
    } else if (command == KAVAUTO_MENU_START_KAV) {
        char kavwin_path[MAX_PATH];
        HINSTANCE result;

        if (!application_path("KAVWIN.EXE", kavwin_path)) {
            report_debug_message("Pfad zu KAVWIN.EXE konnte nicht gebildet "
                                 "werden.");
        } else {
            result = ShellExecuteA(window, "open", kavwin_path,
                                   NULL, NULL, SW_SHOWNORMAL);
            if ((DWORD_PTR)result <= 32U) {
                report_debug_message("KAVWIN.EXE konnte nicht gestartet "
                                     "werden.");
            }
        }
    } else if (command == KAVAUTO_MENU_EXIT) {
        g_quitting = 1;
        stop_notifications();
        DestroyWindow(window);
    }
}

static LRESULT CALLBACK kavauto_window_proc(HWND window, UINT message,
                                             WPARAM wparam, LPARAM lparam)
{
    if (message == KAVAUTO_TRAY_MESSAGE) {
        if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
            show_context_menu(window);
        }
        return 0;
    }
    switch (message) {
    case WM_CLOSE:
        crash_set_step("WM_CLOSE");
        g_quitting = 1;
        stop_notifications();
        DestroyWindow(window);
        return 0;
    case WM_QUERYENDSESSION:
        crash_set_step("WM_QUERYENDSESSION");
        if (!g_shutting_down) {
            g_resume_monitoring = g_monitoring;
        }
        g_shutting_down = 1;
        stop_notifications();
        return TRUE;
    case WM_ENDSESSION:
        crash_set_step("WM_ENDSESSION");
        if (wparam != 0) {
            g_shutting_down = 1;
            g_quitting = 1;
            stop_notifications();
            if (IsWindow(window)) {
                DestroyWindow(window);
            }
        } else {
            g_shutting_down = 0;
            if (g_resume_monitoring && !g_quitting) {
                start_notifications();
            }
            g_resume_monitoring = 0;
        }
        return 0;
    case WM_DESTROY:
        crash_set_step("WM_DESTROY");
        g_quitting = 1;
        stop_notifications();
        Shell_NotifyIconA(NIM_DELETE, &g_tray);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(window, message, wparam, lparam);
}

static int run_event_loop(void)
{
    DWORD result;
    DWORD error;
    unsigned int index;
    MSG message;
    char error_message[MAX_PATH + 128];

    crash_set_step("run_event_loop");
    while (!g_quitting) {
        result = MsgWaitForMultipleObjects(g_notification_count,
                                           g_notifications, FALSE, INFINITE,
                                           QS_ALLINPUT);
        if (result < WAIT_OBJECT_0 + g_notification_count) {
            index = result - WAIT_OBJECT_0;
            if (!FindNextChangeNotification(g_notifications[index])) {
                error = GetLastError();
                wsprintfA(error_message,
                          "Dateiueberwachung fuer '%s' konnte nicht neu "
                          "aktiviert werden (GetLastError=%lu).",
                          g_paths[index], (unsigned long)error);
                report_debug_message(error_message);
                return 1;
            }
            scan_watched_path(g_paths[index]);
        } else if (result == WAIT_OBJECT_0 + g_notification_count) {
            while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
                if (message.message == WM_QUIT) {
                    g_quitting = 1;
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageA(&message);
            }
        } else if (result == WAIT_FAILED) {
            report_debug_message("Wartefunktion fuer Dateiaenderungen ist "
                                 "fehlgeschlagen.");
            return 1;
        } else {
            report_debug_message("Unerwarteter Status der Dateiueberwachung.");
            return 1;
        }
    }
    return 0;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous_instance,
                   LPSTR command_line, int show_command)
{
    WNDCLASSA window_class;
    char ini_path[MAX_PATH];
    char error_message[MAX_PATH + 200];
    const char *database_error;
    int result;

    (void)previous_instance;
    (void)command_line;
    (void)show_command;

    crash_log_init("KAVAUTO");
    crash_set_step("init");
    crash_install_handler();
    crash_log("KAVAUTO", "KAVAUTO starting");

    g_signature_count = 0;
    g_signatures = NULL;
    g_database_dir[0] = '\0';
    g_extended_database = 0;
    g_startup_phase = 1;
    g_notification_count = 0;
    g_monitoring = 0;
    g_quitting = 0;
    g_shutting_down = 0;
    g_resume_monitoring = 0;
    g_splash = NULL;
    g_splash_label = NULL;
    g_instance = instance;

    CoInitialize(NULL);
    show_startup_status("Wird geladen...");

    if (!application_path("KAVAUTO.INI", ini_path)) {
        const char *path_error;

        path_error = kav_get_database_error();
        if (path_error != NULL) {
            report_debug_message(path_error);
            close_startup_status();
            MessageBoxA(NULL, path_error, KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
        }
        CoUninitialize();
        return 1;
    }
    if (!select_database_working_directory()) {
        database_error = kav_get_database_error();
        if (database_error != NULL) {
            lstrcpynA(error_message, database_error, sizeof(error_message));
        } else {
            lstrcpynA(error_message,
                      "Datenbankordner konnte nicht gefunden werden.",
                      sizeof(error_message));
        }
        report_debug_message(error_message);
        close_startup_status();
        MessageBoxA(NULL, error_message, KAV_APP_NAME,
                    MB_OK | MB_ICONERROR);
        CoUninitialize();
        return 1;
    }
    if (!load_watch_paths(ini_path) || !load_database()) {
        close_startup_status();
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }
    crash_set_step("create_window");
    crash_log("KAVAUTO", "KAVAUTO loaded");

    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = kavauto_window_proc;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIconA(instance, MAKEINTRESOURCEA(IDI_KAVAUTO));
    if (window_class.hIcon == NULL) {
        report_debug_message("KAVAUTO-Icon konnte nicht geladen werden.");
        close_startup_status();
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }
    window_class.lpszClassName = KAVAUTO_CLASS;
    if (RegisterClassA(&window_class) == 0) {
        report_debug_message("Fensterklasse konnte nicht registriert werden.");
        close_startup_status();
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }
    g_window = CreateWindowExA(0, KAVAUTO_CLASS, KAV_APP_NAME, WS_POPUP,
                               0, 0, 0, 0, NULL, NULL, instance, NULL);
    if (g_window == NULL) {
        report_debug_message("Verdecktes Tray-Fenster konnte nicht erstellt "
                             "werden.");
        close_startup_status();
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }
    if (!add_tray_icon(g_window)) {
        report_debug_message("System-Tray-Icon konnte nicht erstellt werden.");
        close_startup_status();
        DestroyWindow(g_window);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }
    if (!start_notifications()) {
        close_startup_status();
        DestroyWindow(g_window);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        CoUninitialize();
        return 1;
    }

    /* Ladefenster sofort komplett schliessen, sobald das Tray-Icon steht */
    close_startup_status();

    crash_log("KAVAUTO", "KAVAUTO entering event loop");
    result = run_event_loop();
    crash_set_step("shutdown");
    close_startup_status();
    if (g_window != NULL && IsWindow(g_window)) {
        DestroyWindow(g_window);
        g_window = NULL;
    }
    pump_messages();
    crash_log("KAVAUTO", "KAVAUTO exiting");
    kav_free_clamav_cache();
    kav_free_signatures(g_signatures);
    CoUninitialize();
    return result;
}