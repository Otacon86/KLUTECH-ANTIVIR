#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <objbase.h>
#include "kav.h"
#include "crash.h"
#include "kavres.h"

#define KAV_WINDOW_CLASS "KAVMainWindow"
#define KAV_SCAN_BUTTON 1001
#define KAV_REPORT_FINDING_LIMIT 12
#define KAV_REPORT_DETAILS_SIZE 6144
#define KAV_REPORT_TEXT_SIZE 8192

static HWND g_window;
static HWND g_status;
static HWND g_current_file;
static HWND g_progress;
static HWND g_percent;
static HWND g_scan_button;
static HWND g_counts;
static HINSTANCE g_instance;
static int g_scan_active;
static int g_cancel_requested;
static int g_shutting_down;
static unsigned long g_files_checked;
static unsigned long g_findings;
static KavSignature *g_signatures;
static unsigned long g_signature_count;
static char g_database_name[MAX_PATH];
static int g_signature_mode;
static unsigned int g_callback_count;
static int g_status_known;
static char g_last_status[64];
static char g_status_text[64];
static char g_count_text[80];
static char g_percent_text[16];
static char g_database_status[128];
static unsigned long g_reported_files;
static unsigned long g_report_detail_count;
static int g_report_details_truncated;
static char g_report_details[KAV_REPORT_DETAILS_SIZE];

static LRESULT CALLBACK kav_window_proc(HWND window, UINT message,
                                        WPARAM wparam, LPARAM lparam);

static unsigned long add_count(unsigned long left, unsigned long right)
{
    if (left > 0xffffffffUL - right) {
        return 0xffffffffUL;
    }
    return left + right;
}

static unsigned int progress_percent(unsigned long current,
                                     unsigned long total)
{
    unsigned int percent;
    unsigned long quotient;
    unsigned long remainder;
    unsigned long threshold;

    if (total == 0) {
        return current == 0 ? 0U : 100U;
    }
    if (current >= total) {
        return 100U;
    }
    quotient = total / 100UL;
    remainder = total % 100UL;
    for (percent = 100U; percent > 0U; --percent) {
        threshold = quotient * percent +
                    (remainder * percent + 99UL) / 100UL;
        if (current >= threshold) {
            return percent;
        }
    }
    return 0U;
}

static int pump_messages(void)
{
    MSG message;

    while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            g_cancel_requested = 1;
            PostQuitMessage((int)message.wParam);
            return 1;
        }
        TranslateMessage(&message);
        DispatchMessageA(&message);
        if (g_shutting_down) {
            return 1;
        }
    }
    return g_cancel_requested || g_shutting_down;
}

static int scan_progress(const char *status, const char *file_name,
                         unsigned long current, unsigned long total,
                         unsigned long files_checked,
                         unsigned long matches, void *context)
{
    unsigned int percent;
    int status_changed;
    const char *safe_status;
    const char *safe_file_name;

    (void)context;
    safe_status = status == NULL ? "" : status;
    safe_file_name = file_name == NULL ? "" : file_name;
    status_changed = !g_status_known || strcmp(g_last_status, safe_status) != 0;
    if (status_changed) {
        lstrcpynA(g_last_status, safe_status, sizeof(g_last_status));
        g_last_status[sizeof(g_last_status) - 1] = '\0';
        g_status_known = 1;
    }
    ++g_callback_count;
    if (pump_messages() || g_window == NULL || !IsWindow(g_window)) {
        return 1;
    }
    if (!status_changed && g_callback_count != 1U &&
        (g_callback_count & 0x0fU) != 0) {
        return g_cancel_requested;
    }

    percent = progress_percent(current, total);
    if (g_status != NULL && IsWindow(g_status)) {
        SetWindowTextA(g_status, safe_status);
    }
    if (g_current_file != NULL && IsWindow(g_current_file)) {
        SetWindowTextA(g_current_file, safe_file_name);
    }
    if (g_progress != NULL && IsWindow(g_progress)) {
        SendMessageA(g_progress, PBM_SETPOS, (WPARAM)percent, 0);
    }
    wsprintfA(g_percent_text, "%u %%", percent);
    if (g_percent != NULL && IsWindow(g_percent)) {
        SetWindowTextA(g_percent, g_percent_text);
    }
    wsprintfA(g_count_text, "Geprueft: %lu | Funde: %lu",
              add_count(g_files_checked, files_checked),
              add_count(g_findings, matches));
    if (g_counts != NULL && IsWindow(g_counts)) {
        SetWindowTextA(g_counts, g_count_text);
    }
    return g_cancel_requested;
}

static void update_counts(void)
{
    crash_set_step("update_counts");
    wsprintfA(g_count_text, "Geprueft: %lu | Funde: %lu",
              g_files_checked, g_findings);
    if (g_counts != NULL && IsWindow(g_counts)) {
        SetWindowTextA(g_counts, g_count_text);
    }
}

static int append_text(char *destination, unsigned int capacity,
                       const char *text)
{
    size_t used;
    size_t length;
    size_t available;

    if (destination == NULL || text == NULL || capacity == 0) {
        return 0;
    }
    destination[capacity - 1] = '\0';
    used = strlen(destination);
    length = strlen(text);
    if (used >= capacity - 1) {
        return 0;
    }
    available = capacity - used;
    if (length >= available) {
        if (available > 1) {
            memcpy(destination + used, text, available - 1);
        }
        destination[capacity - 1] = '\0';
        return 0;
    }
    memcpy(destination + used, text, length + 1);
    return 1;
}

static void record_finding(const char *file_name, const char *signature_name,
                           void *context)
{
    char line[MAX_PATH + KAV_MATCH_NAME_SIZE + 32];
    const char *safe_file_name;
    const char *safe_signature_name;

    (void)context;
    safe_file_name = file_name == NULL ? "(unbekannter Pfad)" : file_name;
    safe_signature_name = (signature_name == NULL || signature_name[0] == '\0')
                              ? "unbekannt" : signature_name;
    if (g_reported_files != 0xffffffffUL) {
        ++g_reported_files;
    }
    if (g_report_detail_count >= KAV_REPORT_FINDING_LIMIT) {
        g_report_details_truncated = 1;
        return;
    }
    _snprintf(line, sizeof(line), "  %s [%s]\r\n", safe_file_name,
              safe_signature_name);
    line[sizeof(line) - 1] = '\0';
    if (!append_text(g_report_details, sizeof(g_report_details), line)) {
        g_report_details_truncated = 1;
        return;
    }
    ++g_report_detail_count;
}

static void show_scan_report(int result, unsigned long files_checked,
                             unsigned long matches,
                             unsigned long files_skipped)
{
    char report[KAV_REPORT_TEXT_SIZE];
    char line[256];
    const char *result_text;
    UINT icon;
    HWND owner;

    crash_set_step("show_scan_report");
    g_report_details[sizeof(g_report_details) - 1] = '\0';
    if (result == KAV_SCAN_CANCELLED) {
        result_text = "abgebrochen";
    } else if (result == KAV_SCAN_OK) {
        result_text = "abgeschlossen";
    } else {
        result_text = "mit Fehlern beendet";
    }
    icon = matches != 0 ? MB_ICONWARNING :
           (result == KAV_SCAN_ERROR ? MB_ICONERROR : MB_ICONINFORMATION);
    report[0] = '\0';
    _snprintf(line, sizeof(line), "Scan %s.\r\nGepruefte Dateien: %lu\r\n"
                    "Uebersprungene Dateien: %lu\r\n"
                    "Funde: %lu in %lu Datei(en)\r\n",
              result_text, files_checked, files_skipped, matches,
              g_reported_files);
    line[sizeof(line) - 1] = '\0';
    append_text(report, sizeof(report), line);
    if (g_report_detail_count != 0 && g_report_details[0] != '\0') {
        append_text(report, sizeof(report), "\r\nFunddetails:\r\n");
        append_text(report, sizeof(report), g_report_details);
    }
    if (g_report_details_truncated) {
        append_text(report, sizeof(report),
                    "  ... weitere Funde nicht aufgelistet.\r\n");
    }
    MessageBeep(MB_OK);
    owner = (g_window != NULL && IsWindow(g_window) && !g_shutting_down)
                ? g_window : NULL;
    MessageBoxA(owner, report, KAV_APP_NAME, MB_OK | icon);
}

static int select_directory(HWND owner, char path[MAX_PATH])
{
    BROWSEINFOA browse;
    LPITEMIDLIST item_list;

    if (path == NULL) {
        return 0;
    }
    memset(&browse, 0, sizeof(browse));
    path[0] = '\0';
    browse.hwndOwner = owner;
    browse.lpszTitle = "Laufwerk oder Verzeichnis auswaehlen";
    browse.ulFlags = BIF_RETURNONLYFSDIRS;
    item_list = SHBrowseForFolderA(&browse);
    if (item_list == NULL) {
        return 0;
    }
    if (!SHGetPathFromIDListA(item_list, path)) {
        CoTaskMemFree(item_list);
        MessageBoxA(owner, "Verzeichnispfad konnte nicht gelesen werden.",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        return 0;
    }
    path[MAX_PATH - 1] = '\0';
    CoTaskMemFree(item_list);
    return 1;
}

static void start_scan(void)
{
    char root_path[MAX_PATH];
    unsigned long files_checked;
    unsigned long matches;
    unsigned long files_skipped;
    int result;

    crash_set_step("select_directory");
    if (!select_directory(g_window, root_path)) {
        return;
    }

    crash_set_step("scan_start");
    crash_log("KAVWIN", "Scan started: %s", root_path);

    g_cancel_requested = 0;
    g_scan_active = 1;
    g_callback_count = 0;
    g_status_known = 0;
    g_last_status[0] = '\0';
    files_checked = 0;
    matches = 0;
    files_skipped = 0;
    g_reported_files = 0;
    g_report_detail_count = 0;
    g_report_details_truncated = 0;
    g_report_details[0] = '\0';

    if (g_status != NULL && IsWindow(g_status)) {
        SetWindowTextA(g_status, "Scan wird vorbereitet...");
    }
    if (g_current_file != NULL && IsWindow(g_current_file)) {
        char display_path[MAX_PATH];
        lstrcpynA(display_path, root_path, sizeof(display_path));
        display_path[sizeof(display_path) - 1] = '\0';
        SetWindowTextA(g_current_file, display_path);
    }
    if (g_scan_button != NULL && IsWindow(g_scan_button)) {
        SetWindowTextA(g_scan_button, "Abbrechen");
    }
    if (g_progress != NULL && IsWindow(g_progress)) {
        SendMessageA(g_progress, PBM_SETPOS, 0, 0);
    }
    if (g_percent != NULL && IsWindow(g_percent)) {
        SetWindowTextA(g_percent, "0 %");
    }
    if (g_window != NULL && IsWindow(g_window)) {
        UpdateWindow(g_window);
    }

    crash_set_step("scanning");
    if (g_signature_mode) {
        result = kav_scan_signature_directory_ex(
            root_path, g_signatures, g_signature_count, &files_checked,
            &matches, &files_skipped, scan_progress, NULL, record_finding,
            NULL);
    } else {
        result = kav_scan_directory_ex(
            root_path, g_database_name, &files_checked, &matches,
            &files_skipped, scan_progress, NULL, record_finding, NULL);
    }

    crash_set_step("scan_end");
    g_scan_active = 0;
    g_files_checked = add_count(g_files_checked, files_checked);
    g_findings = add_count(g_findings, matches);

    if (g_window == NULL || !IsWindow(g_window) || g_shutting_down) {
        crash_log("KAVWIN", "Scan ended while window closing (res=%d)", result);
        return;
    }

    if (g_scan_button != NULL && IsWindow(g_scan_button)) {
        SetWindowTextA(g_scan_button, "Scan starten");
    }
    if (result == KAV_SCAN_OK) {
        _snprintf(g_status_text, sizeof(g_status_text),
                  "Fertig - %lu Funde", matches);
        g_status_text[sizeof(g_status_text) - 1] = '\0';
        crash_log("KAVWIN", "Status: %s", g_status_text);
        crash_set_step(g_status_text);
        if (g_status != NULL && IsWindow(g_status)) {
            SetWindowTextA(g_status, g_status_text);
        }
        if (g_progress != NULL && IsWindow(g_progress)) {
            SendMessageA(g_progress, PBM_SETPOS, 100, 0);
        }
        if (g_percent != NULL && IsWindow(g_percent)) {
            SetWindowTextA(g_percent, "100 %");
        }
    } else if (result == KAV_SCAN_CANCELLED) {
        crash_set_step("scan_cancelled");
        if (g_status != NULL && IsWindow(g_status)) {
            SetWindowTextA(g_status, "Abgebrochen");
        }
    } else {
        crash_set_step("scan_error");
        if (g_status != NULL && IsWindow(g_status)) {
            SetWindowTextA(g_status, "Scan mit Fehlern beendet");
        }
    }

    update_counts();
    crash_log("KAVWIN", "Counts updated: files_checked=%lu matches=%lu",
              files_checked, matches);

    if (g_window != NULL && IsWindow(g_window) && !g_shutting_down) {
        show_scan_report(result, files_checked, matches, files_skipped);
    }
    crash_set_step("scan_complete");
    crash_log("KAVWIN", "Scan complete: %lu finds, sigs=%p",
              matches, (void *)g_signatures);
}

static HWND create_control(const char *class_name, const char *text,
                           DWORD style, int x, int y, int width, int height,
                           HMENU identifier)
{
    return CreateWindowExA(0, class_name, text,
                           WS_CHILD | WS_VISIBLE | style,
                           x, y, width, height, g_window, identifier,
                           g_instance, NULL);
}

static int create_controls(void)
{
    HFONT font;

    g_status = create_control("STATIC",
                              "Klutech Antivir 2027 " KAV_VERSION,
                              SS_LEFT, 8, 8, 324, 18, NULL);
    g_current_file = create_control("STATIC", g_database_status,
                                    SS_LEFT | SS_PATHELLIPSIS,
                                    8, 30, 324, 18, NULL);
    g_progress = create_control(PROGRESS_CLASSA, "",
                                0, 8, 52, 230, 18, NULL);
    g_percent = create_control("STATIC", "0 %",
                               SS_LEFT, 246, 52, 58, 18, NULL);
    g_scan_button = create_control("BUTTON", "Scan starten",
                                   BS_PUSHBUTTON, 8, 84, 96, 25,
                                   (HMENU)KAV_SCAN_BUTTON);
    g_counts = create_control("STATIC", "Geprueft: 0 | Funde: 0",
                              SS_LEFT, 112, 88, 220, 18, NULL);
    if (g_status == NULL || g_current_file == NULL ||
        g_progress == NULL || g_percent == NULL ||
        g_scan_button == NULL || g_counts == NULL) {
        return 0;
    }

    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    SendMessageA(g_status, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_current_file, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_percent, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_scan_button, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_counts, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_progress, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageA(g_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    SendMessageA(g_progress, PBM_SETPOS, 0, 0);
    return 1;
}

static LRESULT CALLBACK kav_window_proc(HWND window, UINT message,
                                        WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(wparam) == KAV_SCAN_BUTTON &&
            HIWORD(wparam) == BN_CLICKED) {
            if (g_scan_active) {
                g_cancel_requested = 1;
                SetWindowTextA(g_status, "Abbrechen...");
            } else {
                start_scan();
            }
            return 0;
        }
        break;
    case WM_CLOSE:
        crash_set_step("WM_CLOSE");
        g_cancel_requested = 1;
        DestroyWindow(window);
        return 0;
    case WM_QUERYENDSESSION:
        crash_set_step("WM_QUERYENDSESSION");
        g_shutting_down = 1;
        g_cancel_requested = 1;
        return (LRESULT)TRUE;
    case WM_ENDSESSION:
        crash_set_step("WM_ENDSESSION");
        if (wparam != 0) {
            g_shutting_down = 1;
            g_cancel_requested = 1;
            if (IsWindow(window)) {
                DestroyWindow(window);
            }
        } else {
            g_shutting_down = 0;
        }
        return 0;
    case WM_DESTROY:
        crash_set_step("WM_DESTROY");
        g_cancel_requested = 1;
        g_window = NULL;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(window, message, wparam, lparam);
}

static int has_extension(const char *name, const char *extension)
{
    const char *dot;
    const char *left;
    const char *right;

    if (name == NULL || extension == NULL) {
        return 0;
    }
    dot = strrchr(name, '.');
    if (dot == NULL) {
        return 0;
    }
    left = dot;
    right = extension;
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
    return (*left == '\0' && *right == '\0');
}

int __cdecl kav_ui_run(HINSTANCE instance, int show_command,
                       const char *database_name)
{
    static const char window_title[] =
        "Klutech Antivir 2027 " KAV_VERSION;
    WNDCLASSA window_class;
    RECT window_rect;
    HWND window;
    MSG message;
    int message_result;
    int database_load_result;
    DWORD window_style;
    DWORD database_attributes;
    DWORD database_error_code;
    char database_date[11];
    int loaded;
    int extended_database_mode;
    unsigned long extended_signature_count;
    const char *database_error;

    crash_set_step("kav_ui_run_init");
    g_instance = instance;
    g_database_name[0] = '\0';
    g_database_status[0] = '\0';
    g_signatures = NULL;
    g_signature_count = 0;
    g_signature_mode = 0;
    g_scan_active = 0;
    g_cancel_requested = 0;
    g_shutting_down = 0;
    g_files_checked = 0;
    g_findings = 0;
    g_reported_files = 0;
    g_report_detail_count = 0;
    g_report_details_truncated = 0;
    g_report_details[0] = '\0';
    extended_database_mode = 0;

    if (database_name == NULL || database_name[0] == '\0') {
        loaded = kav_load_default_signatures(&g_signatures,
                                             &g_signature_count,
                                             database_date);
        g_signature_mode = 1;
    } else if (has_extension(database_name, ".dat")) {
        if (strlen(database_name) >= sizeof(g_database_name)) {
            kav_set_database_error(database_name, "database path is too long",
                                   ERROR_BUFFER_OVERFLOW);
            MessageBoxA(NULL, kav_get_database_error(), KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
            return 1;
        }
        lstrcpynA(g_database_name, database_name, sizeof(g_database_name));
        loaded = kav_load_signature_file(g_database_name, &g_signatures,
                                         &g_signature_count, database_date);
        g_signature_mode = 1;
    } else {
        if (strlen(database_name) >= sizeof(g_database_name)) {
            kav_set_database_error(database_name, "database path is too long",
                                   ERROR_BUFFER_OVERFLOW);
            MessageBoxA(NULL, kav_get_database_error(), KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
            return 1;
        }
        database_attributes = GetFileAttributesA(database_name);
        if (database_attributes == INVALID_FILE_ATTRIBUTES) {
            database_error_code = GetLastError();
            kav_set_database_error(database_name, "GetFileAttributesA failed",
                                   database_error_code);
            MessageBoxA(NULL, kav_get_database_error(), KAV_APP_NAME,
                        MB_OK | MB_ICONERROR);
            return 1;
        }
        if ((database_attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            lstrcpynA(g_database_name, database_name, sizeof(g_database_name));
            loaded = KAV_SCAN_OK;
            extended_database_mode = 1;
        } else if (has_extension(database_name, ".hdb") ||
                   has_extension(database_name, ".ndb")) {
            /* Load the .hdb/.ndb file as a signature database */
            lstrcpynA(g_database_name, database_name, sizeof(g_database_name));
            loaded = kav_load_signature_file(g_database_name, &g_signatures,
                                             &g_signature_count, database_date);
            if (loaded == KAV_SCAN_OK && g_signature_count > 0) {
                /* Successfully loaded signatures from .hdb/.ndb file */
                g_signature_mode = 1;
                /* Display signature count */
                wsprintfA(g_database_status, "Virendatenbank: %s (%lu Signaturen)",
                          database_date[0] == '\0' ? "unbekannt" : database_date,
                          g_signature_count);
                g_database_status[sizeof(g_database_status) - 1] = '\0';
                if (g_current_file != NULL && IsWindow(g_current_file)) {
                    SetWindowTextA(g_current_file, g_database_status);
                }
            } else if (loaded == KAV_SCAN_OK && g_signature_count == 0) {
                /* Database loaded but contains no signatures */
                g_signature_mode = 0;
                lstrcpynA(g_database_status, "Virendatenbank: keine Signaturen",
                          sizeof(g_database_status));
                g_database_status[sizeof(g_database_status) - 1] = '\0';
                if (g_current_file != NULL && IsWindow(g_current_file)) {
                    SetWindowTextA(g_current_file, g_database_status);
                }
                loaded = KAV_SCAN_ERROR;
            } else {
                /* Error loading database */
                g_signature_mode = 0;
                lstrcpynA(g_database_status, "Virendatenbank: Ladefehler",
                          sizeof(g_database_status));
                g_database_status[sizeof(g_database_status) - 1] = '\0';
                if (g_current_file != NULL && IsWindow(g_current_file)) {
                    SetWindowTextA(g_current_file, g_database_status);
                }
            }
        } else {
            MessageBoxA(NULL,
                        "Erwartet wird eine .dat-, .hdb- oder .ndb-Datei "
                        "oder ein Datenbankordner.",
                        KAV_APP_NAME, MB_OK | MB_ICONERROR);
            return 1;
        }
        database_date[0] = '\0';
    }
    if (loaded != KAV_SCAN_OK) {
        database_error = kav_get_database_error();
        MessageBoxA(NULL,
                    database_error == NULL
                        ? "Virendatenbank konnte nicht geladen werden."
                        : database_error,
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        return 1;
    }
    if (g_signature_mode) {
        wsprintfA(g_database_status, "Virendatenbank: %s (%lu Signaturen)",
                  database_date[0] == '\0' ? "unbekannt" : database_date,
                  g_signature_count);
    } else if (extended_database_mode) {
        lstrcpynA(g_database_status, "Lade KAVEXT...", sizeof(g_database_status));
    } else {
        lstrcpynA(g_database_status, "Virendatenbank: externe Datenbank",
                  sizeof(g_database_status));
    }

    crash_set_step("create_main_window");
    InitCommonControls();
    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = kav_window_proc;
    window_class.hInstance = instance;
    window_class.hIcon = LoadIconA(instance, MAKEINTRESOURCEA(IDI_KAVWIN));
    if (window_class.hIcon == NULL) {
        MessageBoxA(NULL, "KAVWIN-Icon konnte nicht geladen werden.",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        return 1;
    }
    window_class.hCursor = LoadCursorA(NULL, IDC_ARROW);
    window_class.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    window_class.lpszClassName = KAV_WINDOW_CLASS;
    if (RegisterClassA(&window_class) == 0) {
        MessageBoxA(NULL, "Fensterklasse konnte nicht registriert werden.",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        return 1;
    }

    window_style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                   WS_MINIMIZEBOX;
    SetRect(&window_rect, 0, 0, 340, 120);
    AdjustWindowRect(&window_rect, window_style, FALSE);
    window = CreateWindowExA(0, KAV_WINDOW_CLASS, window_title,
                             window_style, CW_USEDEFAULT, CW_USEDEFAULT,
                             window_rect.right - window_rect.left,
                             window_rect.bottom - window_rect.top,
                             NULL, NULL, instance, NULL);
    if (window == NULL) {
        MessageBoxA(NULL, "Hauptfenster konnte nicht erstellt werden.",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        return 1;
    }
    g_window = window;
    if (!create_controls()) {
        MessageBoxA(window, "Fenster-Steuerelemente konnten nicht erstellt werden.",
                    KAV_APP_NAME, MB_OK | MB_ICONERROR);
        DestroyWindow(window);
        kav_free_clamav_cache();
        kav_free_signatures(g_signatures);
        return 1;
    }
    update_counts();
    ShowWindow(window, show_command);
    UpdateWindow(window);

    if (extended_database_mode) {
        crash_set_step("load_kavext");
        g_cancel_requested = 0;
        g_callback_count = 0;
        g_status_known = 0;
        if (g_scan_button != NULL && IsWindow(g_scan_button)) {
            EnableWindow(g_scan_button, FALSE);
        }
        if (g_status != NULL && IsWindow(g_status)) {
            SetWindowTextA(g_status, "Lade KAVEXT...");
        }
        if (g_current_file != NULL && IsWindow(g_current_file)) {
            SetWindowTextA(g_current_file, g_database_status);
        }
        if (g_window != NULL && IsWindow(g_window)) {
            UpdateWindow(g_window);
        }
        database_load_result = kav_count_clamav_signatures(
            g_database_name, &extended_signature_count, scan_progress, NULL);
        if (g_window != NULL && IsWindow(g_window) && g_scan_button != NULL) {
            EnableWindow(g_scan_button, TRUE);
        }
        if (database_load_result != KAV_SCAN_OK) {
            if (database_load_result == KAV_SCAN_CANCELLED ||
                g_window == NULL || !IsWindow(g_window)) {
                if (g_window != NULL && IsWindow(g_window)) {
                    DestroyWindow(g_window);
                }
                kav_free_clamav_cache();
                kav_free_signatures(g_signatures);
                return 0;
            }
            database_error = kav_get_database_error();
            MessageBoxA(g_window,
                        database_error == NULL
                            ? "Erweiterte Datenbank konnte nicht "
                              "vollstaendig eingelesen werden."
                            : database_error,
                        KAV_APP_NAME, MB_OK | MB_ICONERROR);
            if (g_window != NULL && IsWindow(g_window)) {
                DestroyWindow(g_window);
            }
            kav_free_clamav_cache();
            kav_free_signatures(g_signatures);
            return 1;
        }
        _snprintf(g_database_status, sizeof(g_database_status),
                  "Erweiterte Datenbank: %lu Signaturen",
                  extended_signature_count);
        g_database_status[sizeof(g_database_status) - 1] = '\0';
        if (g_current_file != NULL && IsWindow(g_current_file)) {
            SetWindowTextA(g_current_file, g_database_status);
        }
        if (g_status != NULL && IsWindow(g_status)) {
            SetWindowTextA(g_status, "Bereit");
        }
        if (g_progress != NULL && IsWindow(g_progress)) {
            SendMessageA(g_progress, PBM_SETPOS, 0, 0);
        }
        if (g_percent != NULL && IsWindow(g_percent)) {
            SetWindowTextA(g_percent, "0 %");
        }
    }

    crash_set_step("message_loop");
    while ((message_result = GetMessageA(&message, NULL, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
    crash_set_step("ui_cleanup");
    kav_free_clamav_cache();
    kav_free_signatures(g_signatures);
    return message_result == -1 ? 1 : (int)message.wParam;
}
