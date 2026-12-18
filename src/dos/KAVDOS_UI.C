#include "kavdos_ui.h"
#include "kav.h"

#include <conio.h>
#include <string.h>

/* Forward declaration for INT86 instruction (i86.h prototype) */
extern int int86(int, const union REGS *, union REGS *);

#define KAV_UI_COLS 80
#define KAV_UI_ROWS 25

/* Textmodus-Attribute fuer blauen Hintergrund und grauen Rahmen */
#define KAV_ATTR_BG        0x17U  /* Hellgrau auf Blau */
#define KAV_ATTR_TEXT      0x1FU  /* Weiss auf Blau */
#define KAV_ATTR_HINT      0x1EU  /* Gelb auf Blau */
#define KAV_ATTR_FRAME     0x70U  /* Schwarz auf Hellgrau (Rahmen/Kopf) */
#define KAV_ATTR_FRAME_TXT 0x71U  /* Blau auf Hellgrau */
#define KAV_ATTR_INPUT     0x70U  /* Eingabefeld Schwarz auf Hellgrau */
#define KAV_ATTR_BAR_FILL  0x2FU  /* Weiss auf Gruen */
#define KAV_ATTR_BAR_EMPTY 0x70U  /* Schwarz auf Hellgrau */

#define KAV_CH_TL   ((unsigned char)0xC9)
#define KAV_CH_TR   ((unsigned char)0xBB)
#define KAV_CH_BL   ((unsigned char)0xC8)
#define KAV_CH_BR   ((unsigned char)0xBC)
#define KAV_CH_H    ((unsigned char)0xCD)
#define KAV_CH_V    ((unsigned char)0xBA)
#define KAV_CH_ML   ((unsigned char)0xCC)
#define KAV_CH_MR   ((unsigned char)0xB9)
#define KAV_CH_STL  ((unsigned char)0xDA)
#define KAV_CH_STR  ((unsigned char)0xBF)
#define KAV_CH_SBL  ((unsigned char)0xC0)
#define KAV_CH_SBR  ((unsigned char)0xD9)
#define KAV_CH_SH   ((unsigned char)0xC4)
#define KAV_CH_SV   ((unsigned char)0xB3)
#define KAV_CH_FILL ((unsigned char)0xDB)
#define KAV_CH_EMPT ((unsigned char)0xB0)

static volatile unsigned short *vram_ptr(void)
{
    return (volatile unsigned short *)MK_FP(0xB800U, 0x0000U);
}

static void vram_put_char(int row, int col, unsigned char ch, unsigned char attr)
{
    volatile unsigned short *vram;

    if (row < 0 || row >= KAV_UI_ROWS || col < 0 || col >= KAV_UI_COLS) {
        return;
    }
    vram = vram_ptr();
    vram[row * KAV_UI_COLS + col] =
        (unsigned short)(((unsigned short)attr << 8) | (unsigned short)ch);
}

static void vram_fill_rect(int top, int left, int bottom, int right,
                           unsigned char ch, unsigned char attr)
{
    int r;
    int c;

    for (r = top; r <= bottom; ++r) {
        for (c = left; c <= right; ++c) {
            vram_put_char(r, c, ch, attr);
        }
    }
}

static void vram_write_text(int row, int col, int max_width,
                            const char *text, unsigned char attr)
{
    int i;

    if (text == NULL) {
        return;
    }
    for (i = 0; i < max_width && text[i] != '\0'; ++i) {
        vram_put_char(row, col + i, (unsigned char)text[i], attr);
    }
}

static void vram_write_padded(int row, int col, int width,
                              const char *text, unsigned char attr)
{
    int i;
    int ended;
    unsigned char ch;

    ended = (text == NULL);
    for (i = 0; i < width; ++i) {
        if (!ended && text[i] == '\0') {
            ended = 1;
        }
        ch = ended ? (unsigned char)' ' : (unsigned char)text[i];
        vram_put_char(row, col + i, ch, attr);
    }
}

static void vram_draw_double_box(int top, int left, int bottom, int right,
                                 unsigned char attr)
{
    int i;

    vram_put_char(top, left, KAV_CH_TL, attr);
    vram_put_char(top, right, KAV_CH_TR, attr);
    vram_put_char(bottom, left, KAV_CH_BL, attr);
    vram_put_char(bottom, right, KAV_CH_BR, attr);
    for (i = left + 1; i < right; ++i) {
        vram_put_char(top, i, KAV_CH_H, attr);
        vram_put_char(bottom, i, KAV_CH_H, attr);
    }
    for (i = top + 1; i < bottom; ++i) {
        vram_put_char(i, left, KAV_CH_V, attr);
        vram_put_char(i, right, KAV_CH_V, attr);
    }
}

static void vram_draw_single_box(int top, int left, int bottom, int right,
                                 unsigned char attr)
{
    int i;

    vram_put_char(top, left, KAV_CH_STL, attr);
    vram_put_char(top, right, KAV_CH_STR, attr);
    vram_put_char(bottom, left, KAV_CH_SBL, attr);
    vram_put_char(bottom, right, KAV_CH_SBR, attr);
    for (i = left + 1; i < right; ++i) {
        vram_put_char(top, i, KAV_CH_SH, attr);
        vram_put_char(bottom, i, KAV_CH_SH, attr);
    }
    for (i = top + 1; i < bottom; ++i) {
        vram_put_char(i, left, KAV_CH_SV, attr);
        vram_put_char(i, right, KAV_CH_SV, attr);
    }
}

static void bios_set_cursor(int row, int col)
{
    union REGS regs;

    regs.h.ah = 0x02;
    regs.h.bh = 0x00;
    regs.h.dh = (unsigned char)row;
    regs.h.dl = (unsigned char)col;
    int86(0x10, &regs, &regs);
}

static void bios_set_cursor_shape(unsigned short shape)
{
    union REGS regs;

    regs.h.ah = 0x01;
    regs.x.cx = shape;
    int86(0x10, &regs, &regs);
}

void kav_ui_init_screen(void)
{
    char title[80];
    int title_len;
    int title_col;
    const char *menu_title;
    int menu_title_len;
    int menu_title_col;

    vram_fill_rect(0, 0, KAV_UI_ROWS - 1, KAV_UI_COLS - 1, ' ', KAV_ATTR_BG);
    vram_draw_double_box(0, 0, KAV_UI_ROWS - 1, KAV_UI_COLS - 1, KAV_ATTR_FRAME);

    vram_fill_rect(0, 1, KAV_UI_ROWS - 1, 1, ' ', KAV_ATTR_FRAME);
    vram_fill_rect(0, KAV_UI_COLS - 2, KAV_UI_ROWS - 1, KAV_UI_COLS - 2, ' ', KAV_ATTR_FRAME);

    vram_fill_rect(1, 1, 1, KAV_UI_COLS - 2, ' ', KAV_ATTR_FRAME);
    sprintf(title, "KLUTECH ANTIVIR %s - DOS Virenscanner", KAV_VERSION);
    title_len = (int)strlen(title);
    title_col = 1 + (78 - title_len) / 2;
    if (title_col < 1) {
        title_col = 1;
    }
    vram_write_text(1, title_col, 78 - title_col, title, KAV_ATTR_FRAME);

    vram_put_char(2, 0, KAV_CH_ML, KAV_ATTR_FRAME);
    vram_put_char(2, KAV_UI_COLS - 1, KAV_CH_MR, KAV_ATTR_FRAME);
    vram_fill_rect(2, 1, 2, KAV_UI_COLS - 2, KAV_CH_H, KAV_ATTR_FRAME);

    vram_draw_single_box(3, 2, 12, 77, KAV_ATTR_FRAME);
    menu_title = " Hauptmenue ";
    menu_title_len = (int)strlen(menu_title);
    menu_title_col = 2 + (76 - menu_title_len) / 2;
    if (menu_title_col < 3) {
        menu_title_col = 3;
    }
    vram_write_text(3, menu_title_col, 77 - menu_title_col,
                    menu_title, KAV_ATTR_FRAME);
    vram_write_padded(4, 4, 71,
                      "Bitte Scan-Option waehlen:", KAV_ATTR_HINT);
    vram_write_padded(5, 4, 71,
                      "[1] Laufwerk A: scannen", KAV_ATTR_TEXT);
    vram_write_padded(6, 4, 71,
                      "[2] Laufwerk B: scannen", KAV_ATTR_TEXT);
    vram_write_padded(7, 4, 71,
                      "[3] Laufwerk C:\\ scannen", KAV_ATTR_TEXT);
    vram_write_padded(8, 4, 71,
                      "[4] Manueller Pfad / Suchmuster", KAV_ATTR_TEXT);
    vram_write_padded(9, 4, 71,
                      "    (Beispiele: D:\\*.*, D:\\TOOLS\\*.*, C:\\TEMP\\*.EXE)",
                      KAV_ATTR_BG);
    vram_write_padded(10, 4, 71,
                      "[0] Beenden (zurueck zu MS-DOS)", KAV_ATTR_TEXT);
    vram_write_padded(11, 4, 71, "", KAV_ATTR_BG);

    vram_fill_rect(23, 1, 23, KAV_UI_COLS - 2, ' ', KAV_ATTR_FRAME);

    bios_set_cursor_shape(0x2000U);
    bios_set_cursor(23, 66);
}

void kav_ui_open_scan_window(void)
{
    const char *scan_title;
    int scan_title_len;
    int scan_title_col;

    vram_draw_single_box(13, 2, 22, 77, KAV_ATTR_FRAME);
    scan_title = " Virenpruefung ";
    scan_title_len = (int)strlen(scan_title);
    scan_title_col = 2 + (76 - scan_title_len) / 2;
    if (scan_title_col < 3) {
        scan_title_col = 3;
    }
    vram_write_text(13, scan_title_col, 77 - scan_title_col,
                    scan_title, KAV_ATTR_FRAME);
    kav_ui_update_progress(0U, 0UL, 0UL, 0UL, "Bereit.", "");
}

void kav_ui_restore_screen(void)
{
    vram_fill_rect(0, 0, KAV_UI_ROWS - 1, KAV_UI_COLS - 1, ' ', 0x07U);
    bios_set_cursor_shape(0x0607U);
    bios_set_cursor(0, 0);
}

static int menu_screen_ready = 0;

int show_main_menu(void)
{
    if (!menu_screen_ready) {
        kav_ui_init_screen();
        menu_screen_ready = 1;
    }
    return getch();
}

void kav_ui_menu_refresh(void)
{
    menu_screen_ready = 0;
}

void kav_ui_update_progress(unsigned int percent,
                            unsigned long checked,
                            unsigned long findings,
                            unsigned long skipped,
                            const char *status,
                            const char *current_item)
{
    unsigned int filled;
    unsigned int i;
    unsigned int fu_len;
    char line[76];
    char pct_text[8];

    if (percent > 100U) {
        percent = 100U;
    }
    (void)skipped;
    (void)findings;

    vram_write_text(14, 4, 8, "Pruefe: ", KAV_ATTR_HINT);
    vram_write_padded(14, 12, 64,
                      current_item != NULL ? current_item : "", KAV_ATTR_TEXT);

    vram_write_text(15, 4, 13, "Fortschritt:", KAV_ATTR_TEXT);
    vram_put_char(15, 17, '[', KAV_ATTR_TEXT);
    filled = (percent * 50U) / 100U;
    for (i = 0U; i < 50U; ++i) {
        if (i < filled) {
            vram_put_char(15, 18 + (int)i, KAV_CH_FILL, KAV_ATTR_BAR_FILL);
        } else {
            vram_put_char(15, 18 + (int)i, KAV_CH_EMPT, KAV_ATTR_BAR_EMPTY);
        }
    }
    vram_put_char(15, 68, ']', KAV_ATTR_TEXT);
    sprintf(pct_text, "%3u%%", percent);
    vram_write_padded(15, 70, 5, pct_text, KAV_ATTR_HINT);

    sprintf(line,
            "Geprueft: %-8lu   Prozent: %3u%%",
            checked, percent);
    vram_write_padded(16, 4, 71, line, KAV_ATTR_TEXT);

    if (status != NULL && status[0] != '\0') {
        line[0] = (char)'F';
        line[1] = (char)'U';
        line[2] = (char)'N';
        line[3] = (char)'D';
        line[4] = (char)':';
        line[5] = (char)' ';
        fu_len = 0U;
        while (status[fu_len] != '\0' &&
               (6U + fu_len) < (sizeof(line) - 1U)) {
            line[6U + fu_len] = status[fu_len];
            ++fu_len;
        }
        line[6U + fu_len] = '\0';
        vram_write_padded(17, 4, 71, line, KAV_ATTR_HINT);
    } else {
        vram_write_padded(17, 4, 71, "", KAV_ATTR_TEXT);
    }
}

int kav_ui_prompt_path(char *buffer, unsigned int buffer_size)
{
    unsigned int pos;
    int ch;
    int field_col;
    int field_width;

    if (buffer == NULL || buffer_size < 2U) {
        return 0;
    }

    kav_ui_open_scan_window();

    field_col = 18;
    field_width = 57;
    pos = 0U;
    buffer[0] = '\0';

    vram_write_padded(14, 4, 71,
                      "Manueller Pfad / Suchmuster (Enter = Start, ESC = Zurueck):",
                      KAV_ATTR_HINT);
    vram_write_text(15, 4, 14, "Pfad/Muster: ", KAV_ATTR_TEXT);
    vram_write_padded(15, field_col, field_width, "", KAV_ATTR_INPUT);
    vram_write_padded(16, 4, 71, "", KAV_ATTR_TEXT);
    vram_write_padded(17, 4, 71, "", KAV_ATTR_TEXT);
    vram_write_padded(21, 4, 71,
                      "Beispiele: D:\\*.*, D:\\TOOLS\\*.*, C:\\TEMP\\*.EXE",
                      KAV_ATTR_BG);

    bios_set_cursor_shape(0x0607U);
    bios_set_cursor(15, field_col);

    for (;;) {
        ch = getch();
        if (ch == 0 || ch == 0xE0) {
            (void)getch();
            continue;
        }
        if (ch == 27 || ch == 'Q' || ch == 'q') {
            bios_set_cursor_shape(0x2000U);
            return 0;
        }
        if (ch == '\r' || ch == '\n') {
            buffer[pos] = '\0';
            bios_set_cursor_shape(0x2000U);
            return 1;
        }
        if (ch == '\b') {
            if (pos > 0U) {
                pos--;
                buffer[pos] = '\0';
                vram_write_padded(15, field_col, field_width,
                                  buffer, KAV_ATTR_INPUT);
                bios_set_cursor(15, field_col +
                                (int)(pos < (unsigned int)field_width
                                      ? pos : (unsigned int)field_width - 1U));
            }
            continue;
        }
        if (ch >= 32 && ch <= 126 && pos + 1U < buffer_size) {
            buffer[pos++] = (char)ch;
            buffer[pos] = '\0';
            if (pos <= (unsigned int)field_width) {
                vram_write_padded(15, field_col, field_width,
                                  buffer, KAV_ATTR_INPUT);
                bios_set_cursor(15, field_col + (int)pos);
            } else {
                vram_write_padded(15, field_col, field_width,
                                  buffer + (pos - (unsigned int)field_width),
                                  KAV_ATTR_INPUT);
                bios_set_cursor(15, field_col + field_width - 1);
            }
        }
    }
}

void kav_ui_show_result(const char *title,
                        const char *line1,
                        const char *line2)
{
    int r;

    kav_ui_open_scan_window();
    for (r = 15; r <= 19; ++r) {
        vram_write_padded(r, 4, 71, "", KAV_ATTR_TEXT);
    }
    vram_write_padded(14, 4, 71, title != NULL ? title : "", KAV_ATTR_HINT);
    vram_write_padded(20, 4, 71, line1 != NULL ? line1 : "", KAV_ATTR_TEXT);
    vram_write_padded(21, 4, 71, line2 != NULL ? line2 : "", KAV_ATTR_HINT);
    bios_set_cursor_shape(0x2000U);
    (void)getch();
}

int kav_ui_confirm_scan(const char *drive_letter_str)
{
    int ch;
    char msg[80];

    if (drive_letter_str == NULL) {
        return 0;
    }

    vram_write_padded(4, 4, 71, "Laufwerk bereit. Scan jetzt starten?",
                      KAV_ATTR_HINT);
    sprintf(msg, "%s Laufwerk. [J]a / [N]ein / [ESC] Abbruch",
            drive_letter_str);
    vram_write_padded(5, 4, 71, msg, KAV_ATTR_TEXT);
    vram_write_padded(6, 4, 71, "Warte auf Eingabe...", KAV_ATTR_TEXT);
    vram_write_padded(7, 4, 71, "", KAV_ATTR_TEXT);
    vram_write_padded(8, 4, 71, "", KAV_ATTR_TEXT);
    vram_write_padded(9, 4, 71, "", KAV_ATTR_TEXT);
    vram_write_padded(10, 4, 71, "", KAV_ATTR_TEXT);

    bios_set_cursor_shape(0x2000U);

    for (;;) {
        ch = getch();
        if (ch == 0 || ch == 0xE0) {
            (void)getch();
            continue;
        }
        if (ch == 27) {
            return 0;
        }
        if (ch == 'J' || ch == 'j' || ch == '\r' || ch == '\n') {
            return 1;
        }
        if (ch == 'N' || ch == 'n') {
            return 0;
        }
    }
}

void kav_ui_set_database_line(const char *db_path, int in_xms,
                              unsigned long sig_count)
{
    char line[80];
    const char *mem;
    unsigned int len;
    int col;

    mem = in_xms ? "XMS" : "RAM";
    if (db_path != NULL && db_path[0] != '\0') {
        sprintf(line, "DB-Zugriff:(rb) %-22.22s [%s] %lu Sig. [0-4]",
                db_path, mem, sig_count);
    } else {
        sprintf(line, "DB-Zugriff:(rb) [keine DB geladen]       Wahl:[0-4]");
    }

    len = 0U;
    while (len < 74U && line[len] != '\0') {
        ++len;
    }
    line[len] = '\0';

    col = 1 + (78 - (int)len) / 2;
    if (col < 3) {
        col = 3;
    }

    vram_fill_rect(23, 1, 23, KAV_UI_COLS - 2, ' ', KAV_ATTR_FRAME);
    vram_write_text(23, col, (int)len, line, KAV_ATTR_FRAME);
}