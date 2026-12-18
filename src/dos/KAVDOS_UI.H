#ifndef KAVDOS_UI_H
#define KAVDOS_UI_H

#include <stdio.h>
#include <stdlib.h>
#include <dos.h>

#ifndef MAX_PATH
#define MAX_PATH 128
#endif
#define MAX_DRIVES 4

typedef struct {
    char drive;
    char path[MAX_PATH];
} SCAN_PARAMS;

void kav_ui_init_screen(void);
void kav_ui_restore_screen(void);
void kav_ui_open_scan_window(void);
int show_main_menu(void);
void kav_ui_menu_refresh(void);
int kav_ui_prompt_path(char *buffer, unsigned int buffer_size);
void kav_ui_update_progress(unsigned int percent,
                            unsigned long checked,
                            unsigned long findings,
                            unsigned long skipped,
                            const char *status,
                            const char *current_item);
void kav_ui_show_result(const char *title,
                        const char *line1,
                        const char *line2);
void kav_ui_set_database_line(const char *db_path, int in_xms,
                              unsigned long sig_count);
void scan_drive(const char *drive);
void scan_manual_path(const char *path);

/* Bestaetigungsabfrage vor Scan-Start: Liefert 1 bei J/Enter, 0 bei N/ESC */
int kav_ui_confirm_scan(const char *drive_letter_str);

#endif /* KAVDOS_UI_H */