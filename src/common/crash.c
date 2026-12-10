#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Win32-only crash handler (DOS-Builds ignorieren diesen Code) */
#if defined(_WIN32) || defined(__NT__) || defined(WIN95) || defined(WINNT)

#include <windows.h>

char g_crash_log_path[MAX_PATH];

static char g_crash_step[128] = "initialisierung";

static void write_line_immediate(void *line)
{
    HANDLE hFile;
    DWORD written;
    DWORD len;

    if (line == NULL) {
        return;
    }
    len = (DWORD)strlen(line);
    if (len == 0) {
        return;
    }
    hFile = CreateFileA(
        g_crash_log_path,
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        NULL
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        return;
    }
    SetFilePointer(hFile, 0, NULL, FILE_END);
    WriteFile(hFile, line, len, &written, NULL);
    FlushFileBuffers(hFile);
    CloseHandle(hFile);
}

void crash_log_init(const char *exe_name)
{
    char module_path[MAX_PATH];
    char *slash;
    char *fslash;

    (void)exe_name;
    module_path[0] = '\0';
    if (GetModuleFileNameA(NULL, module_path, MAX_PATH) > 0) {
        module_path[MAX_PATH - 1] = '\0';
        slash = strrchr(module_path, '\\');
        fslash = strrchr(module_path, '/');
        if (fslash != NULL && (slash == NULL || fslash > slash)) {
            slash = fslash;
        }
        if (slash != NULL) {
            *(slash + 1) = '\0';
            if (strlen(module_path) + strlen("crash.log") < MAX_PATH) {
                lstrcpyA(g_crash_log_path, module_path);
                lstrcatA(g_crash_log_path, "crash.log");
            }
        }
    }
}

void crash_set_step(const char *step)
{
    if (step == NULL || step[0] == '\0') {
        lstrcpynA(g_crash_step, "(null)", sizeof(g_crash_step));
        return;
    }
    lstrcpynA(g_crash_step, step, sizeof(g_crash_step));
    g_crash_step[sizeof(g_crash_step) - 1] = '\0';
}

void crash_log(const char *prefix, const char *format, ...)
{
    char msg[512];
    char line[700];
    va_list args;
    const char *safe_prefix;

    safe_prefix = (prefix != NULL && prefix[0] != '\0') ? prefix : "APP";
    if (format == NULL) {
        format = "(null)";
    }

    va_start(args, format);
    vsnprintf(msg, sizeof(msg), format, args);
    va_end(args);
    msg[sizeof(msg) - 1] = '\0';

    snprintf(line, sizeof(line), "[%s] [%s] %s\r\n", safe_prefix, g_crash_step, msg);
    line[sizeof(line) - 1] = '\0';
    write_line_immediate(line);
}

static LONG WINAPI crash_seh_filter(EXCEPTION_POINTERS *ep)
{
    void *exc_addr = NULL;
    void *eax_val = NULL;
    void *edx_val = NULL;
    DWORD exc_code = 0;

    if (ep != NULL) {
        if (ep->ExceptionRecord != NULL) {
            exc_addr = ep->ExceptionRecord->ExceptionAddress;
            exc_code = ep->ExceptionRecord->ExceptionCode;
        }
        if (ep->ContextRecord != NULL) {
            eax_val = (void *)(ULONG_PTR)ep->ContextRecord->Eax;
            edx_val = (void *)(ULONG_PTR)ep->ContextRecord->Edx;
        }
    }

    crash_log("CRASH", "Code=0x%08lX Addr=%p EAX=%p EDX=%p",
              (unsigned long)exc_code, exc_addr, eax_val, edx_val);
    return EXCEPTION_EXECUTE_HANDLER;
}

int crash_install_handler(void)
{
    SetUnhandledExceptionFilter(crash_seh_filter);
    return 1;
}

#endif
