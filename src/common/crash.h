#ifndef CRASH_H
#define CRASH_H

/* Win32-only crash handler (DOS-Builds ignorieren diesen Code) */
#if defined(_WIN32) || defined(__NT__) || defined(WIN95) || defined(WINNT)

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

void crash_log_init(const char *exe_name);
void crash_set_step(const char *step);
void crash_log(const char *prefix, const char *format, ...);
int crash_install_handler(void);

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 or above */

#endif /* CRASH_H */
