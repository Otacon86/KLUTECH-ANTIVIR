#include "kavdos.h"
#include "kavdos_ui.h"
#include <conio.h>
#include <dos.h>
#include <errno.h>
#include <io.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* XMS-Steuerung (HIMEM.SYS via INT 0x2F AX=0x4300) */
static int xms_available;
static unsigned short xms_seg;
static unsigned short xms_off;
static unsigned long xms_db_handle;
static unsigned long xms_db_size;
static void __far *xms_db_ptr;
static void (__far *xms_entry)(void) = NULL;

/* Vorwaertsdeklaration fuer Debug-Log */
static void kav_debug_log(const char *tag, int code, const char *detail);

/* INT 24h Critical-Error-Handler */
static int (__interrupt __far *old_int24)(void);
static volatile int int24_triggered = 0;

/* RAM-Fallback fuer Datenbank (wenn XMS nicht verfuegbar) */
static unsigned char *ram_db_buf = NULL;
static unsigned long ram_db_size = 0;
static int database_in_ram = 0;
static int database_in_xms = 0;

static int xms_detect(void)
{
    union REGS regs;
    struct SREGS sregs;

    xms_available = 0;
    xms_seg = 0;
    xms_off = 0;
    xms_entry = NULL;

    memset(&regs, 0, sizeof(regs));
    segread(&sregs);
    regs.x.ax = 0x4300;
    int86x(0x2F, &regs, &regs, &sregs);
    if (regs.h.al != 0x80) {
        return 0;
    }

    memset(&regs, 0, sizeof(regs));
    segread(&sregs);
    regs.x.ax = 0x4310;
    int86x(0x2F, &regs, &regs, &sregs);
    xms_seg = sregs.es;
    xms_off = regs.x.bx;
    if (xms_seg == 0 && xms_off == 0) {
        return 0;
    }

    xms_entry = (void (__far *)(void))MK_FP(xms_seg, xms_off);
    xms_available = 1;
    return 1;
}

static unsigned long xms_alloc(unsigned long kb)
{
    void (__far *fn)(void);
    unsigned short handle = 0;
    unsigned short req_kb;
    unsigned short ret_ax = 0;

    if (!xms_available || xms_entry == NULL || kb == 0UL || kb > 0xFFFFUL) {
        return 0UL;
    }

    fn = xms_entry;
    req_kb = (unsigned short)kb;

    __asm {
        push    bx
        push    cx
        push    si
        push    di
        push    ds
        push    es
        mov     ah, 0x09
        mov     dx, word ptr [req_kb]
        call    dword ptr [fn]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        pop     bx
        mov     word ptr [ret_ax], ax
        mov     word ptr [handle], dx
    }
    if (ret_ax != 1U || handle == 0U) {
        return 0UL;
    }
    return (unsigned long)handle;
}

static int xms_lock(unsigned long handle, void __far **ptr)
{
    void (__far *fn)(void);
    unsigned short xms_handle;
    unsigned short ret_ax = 0;
    unsigned short lin_lo = 0;
    unsigned short lin_hi = 0;

    if (!xms_available || xms_entry == NULL ||
        handle == 0UL || handle > 0xFFFFUL) {
        return 0;
    }

    fn = xms_entry;
    xms_handle = (unsigned short)handle;

    __asm {
        push    bx
        push    cx
        push    si
        push    di
        push    ds
        push    es
        mov     ah, 0x0C
        mov     dx, word ptr [xms_handle]
        call    dword ptr [fn]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        mov     word ptr [ret_ax], ax
        mov     word ptr [lin_lo], bx
        mov     word ptr [lin_hi], dx
        pop     bx
    }
    if (ret_ax != 1U) {
        return 0;
    }
    if (ptr != NULL) {
        *ptr = MK_FP(lin_hi, lin_lo);
    }
    return 1;
}

static void xms_unlock(unsigned long handle)
{
    void (__far *fn)(void);
    unsigned short xms_handle;
    unsigned short ret_ax = 0;

    if (!xms_available || xms_entry == NULL ||
        handle == 0UL || handle > 0xFFFFUL) {
        return;
    }

    fn = xms_entry;
    xms_handle = (unsigned short)handle;

    __asm {
        push    bx
        push    cx
        push    si
        push    di
        push    ds
        push    es
        mov     ah, 0x0D
        mov     dx, word ptr [xms_handle]
        call    dword ptr [fn]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        pop     bx
        mov     word ptr [ret_ax], ax
    }
    (void)ret_ax;
}

static void xms_free(unsigned long handle)
{
    void (__far *fn)(void);
    unsigned short xms_handle;
    unsigned short ret_ax = 0;

    if (!xms_available || xms_entry == NULL ||
        handle == 0UL || handle > 0xFFFFUL) {
        return;
    }

    fn = xms_entry;
    xms_handle = (unsigned short)handle;

    __asm {
        push    bx
        push    cx
        push    si
        push    di
        push    ds
        push    es
        mov     ah, 0x0A
        mov     dx, word ptr [xms_handle]
        call    dword ptr [fn]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        pop     bx
        mov     word ptr [ret_ax], ax
    }
    (void)ret_ax;
}

#pragma pack(push, 1)
typedef struct XMSMoveStruct {
    unsigned long length;
    unsigned short source_handle;
    unsigned long source_offset;
    unsigned short dest_handle;
    unsigned long dest_offset;
} XMSMoveStruct;
#pragma pack(pop)

static int xms_move_to(void __far *dest, unsigned long dest_handle,
                       const void __far *src, unsigned long src_handle,
                       unsigned long length)
{
    XMSMoveStruct move;
    void (__far *fn)(void);
    unsigned short move_seg;
    unsigned short move_off;
    unsigned short ret_ax = 0;

    if (!xms_available || xms_entry == NULL ||
        length == 0UL || (length & 1UL) != 0UL) {
        return 0;
    }

    move.length = length;
    move.source_handle = (unsigned short)src_handle;
    move.source_offset = ((unsigned long)FP_SEG(src) << 16) |
                         (unsigned long)FP_OFF(src);
    move.dest_handle = (unsigned short)dest_handle;
    move.dest_offset = ((unsigned long)FP_SEG(dest) << 16) |
                       (unsigned long)FP_OFF(dest);

    fn = xms_entry;
    move_seg = FP_SEG(&move);
    move_off = FP_OFF(&move);

    __asm {
        push    bx
        push    cx
        push    si
        push    di
        push    ds
        push    es
        mov     ax, word ptr [move_seg]
        mov     ds, ax
        mov     si, word ptr [move_off]
        mov     ah, 0x0B
        call    dword ptr [fn]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     cx
        pop     bx
        mov     word ptr [ret_ax], ax
    }
    return (ret_ax == 1U) ? 1 : 0;
}

static int __interrupt __far int24_handler(void)
{
    int24_triggered = 1;
    __asm {
        mov     al, 3
    }
    return 3;
}

static void install_int24(void)
{
    union REGS regs;
    struct SREGS sregs;

    regs.h.ah = 0x35;
    regs.h.al = 0x24;
    int86x(0x21, &regs, &regs, &sregs);
    old_int24 = (int (__interrupt __far *)(void))MK_FP(sregs.es, regs.x.bx);

    regs.h.ah = 0x25;
    regs.h.al = 0x24;
    regs.x.dx = FP_OFF(int24_handler);
    sregs.ds = FP_SEG(int24_handler);
    int86x(0x21, &regs, &regs, &sregs);
}

static void restore_int24(void)
{
    union REGS regs;
    struct SREGS sregs;

    if (old_int24 == NULL) {
        return;
    }
    regs.h.ah = 0x25;
    regs.h.al = 0x24;
    regs.x.dx = FP_OFF(old_int24);
    sregs.ds = FP_SEG(old_int24);
    int86x(0x21, &regs, &regs, &sregs);
}

static void kav_debug_log(const char *tag, int code, const char *detail)
{
    FILE *log;
    log = fopen("DEBUG.TXT", "a");
    if (log != NULL) {
        fprintf(log, "[%s] code=%d detail=%s\n",
                tag != NULL ? tag : "",
                code,
                detail != NULL ? detail : "");
        fflush(log);
        fclose(log);
    }
}

static void cleanup_database_memory(void)
{
    if (xms_db_handle != 0UL) {
        xms_unlock(xms_db_handle);
        xms_free(xms_db_handle);
        xms_db_handle = 0UL;
        xms_db_size = 0UL;
        xms_db_ptr = NULL;
    }
    if (ram_db_buf != NULL) {
        free(ram_db_buf);
        ram_db_buf = NULL;
        ram_db_size = 0UL;
    }
    database_in_xms = 0;
    database_in_ram = 0;
}

static int load_database_to_xms(const char *path)
{
    FILE *file;
    long file_size;
    unsigned long kb_needed;
    unsigned long handle;
    void __far *ptr;
    unsigned char *conv_buf;
    unsigned long total_read;
    unsigned long to_read;
    size_t chunk;
    unsigned long move_len;
    void __far *dest_ptr;
    int locked;

    file = fopen(path, "rb");
    if (file == NULL) {
        kav_debug_log("DB_FOPEN", -1, path);
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    file_size = ftell(file);
    if (file_size <= 0L) {
        fclose(file);
        return -1;
    }
    rewind(file);

    kb_needed = ((unsigned long)file_size + 1023UL) / 1024UL;
    if (kb_needed == 0UL) {
        kb_needed = 1UL;
    }

    if (!xms_available || xms_entry == NULL || kb_needed > 0xFFFFUL) {
        fclose(file);
        return -1;
    }

    kav_debug_log("XMS_ALLOC_BEGIN", 0, path);
    handle = xms_alloc(kb_needed);
    if (handle == 0UL) {
        kav_debug_log("XMS_ALLOC", -1, path);
        fclose(file);
        return -1;
    }
    kav_debug_log("XMS_ALLOC_OK", (int)handle, path);

    locked = 0;
    ptr = NULL;
    kav_debug_log("XMS_LOCK_BEGIN", 0, path);
    if (!xms_lock(handle, &ptr)) {
        kav_debug_log("XMS_LOCK", -1, path);
        xms_free(handle);
        fclose(file);
        return -1;
    }
    locked = 1;
    kav_debug_log("XMS_LOCK_OK", 0, path);

    conv_buf = (unsigned char *)malloc(4098U);
    if (conv_buf == NULL) {
        kav_debug_log("XMS_MALLOC", -1, path);
        if (locked) {
            xms_unlock(handle);
        }
        xms_free(handle);
        fclose(file);
        return -1;
    }

    kav_debug_log("XMS_MOVE_BEGIN", 0, path);
    total_read = 0UL;
    while (total_read < (unsigned long)file_size) {
        to_read = (unsigned long)file_size - total_read;
        if (to_read > 4096UL) {
            to_read = 4096UL;
        }
        chunk = fread(conv_buf, 1, (size_t)to_read, file);
        if (chunk == 0) {
            break;
        }
        move_len = (unsigned long)chunk;
        if ((move_len & 1UL) != 0UL) {
            conv_buf[chunk] = 0;
            move_len++;
        }
        dest_ptr = MK_FP((unsigned short)((total_read >> 16) & 0xFFFFU),
                         (unsigned short)(total_read & 0xFFFFU));
        if (!xms_move_to(dest_ptr, handle, conv_buf, 0UL, move_len)) {
            kav_debug_log("XMS_MOVE", -1, path);
            free(conv_buf);
            fclose(file);
            if (locked) {
                xms_unlock(handle);
            }
            xms_free(handle);
            return -1;
        }
        total_read += (unsigned long)chunk;
    }
    fclose(file);
    free(conv_buf);

    if (total_read < (unsigned long)file_size) {
        kav_debug_log("XMS_READ", -1, path);
        if (locked) {
            xms_unlock(handle);
        }
        xms_free(handle);
        return -1;
    }

    xms_db_handle = handle;
    xms_db_size = (unsigned long)file_size;
    xms_db_ptr = ptr;
    kav_debug_log("XMS_MOVE_OK", 0, path);
    return 0;
}

static int load_database_to_ram(const char *path)
{
    FILE *file;
    long file_size;
    unsigned char *buf;
    size_t total_read;
    size_t chunk;

    file = fopen(path, "rb");
    if (file == NULL) {
        kav_debug_log("RAM_FOPEN", -1, path);
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    file_size = ftell(file);
    if (file_size <= 0L || (unsigned long)file_size > 65534UL) {
        kav_debug_log("RAM_SIZE", (int)(file_size > 65534L ? -2 : -1), path);
        fclose(file);
        return -1;
    }
    rewind(file);

    buf = (unsigned char *)malloc((size_t)file_size);
    if (buf == NULL) {
        kav_debug_log("RAM_MALLOC", -1, path);
        fclose(file);
        return -1;
    }

    total_read = 0;
    while ((unsigned long)total_read < (unsigned long)file_size) {
        chunk = fread(buf + total_read, 1,
                      (size_t)((unsigned long)file_size - (unsigned long)total_read), file);
        if (chunk == 0) {
            break;
        }
        total_read += chunk;
    }
    fclose(file);

    if ((unsigned long)total_read < (unsigned long)file_size) {
        kav_debug_log("RAM_READ", -1, path);
        free(buf);
        return -1;
    }

    ram_db_buf = buf;
    ram_db_size = (unsigned long)file_size;
    return 0;
}

static int run_interactive_menu(void);
static void scan_path_interactive(const char *path);

/* Globaler Scan-Status */
static KavDosScanState scan_state;
static char default_database_path[KAV_DOS_PATH_SIZE];
static unsigned long signature_count;
static char signature_date[11];
static char file_date[11];
static char program_dir[KAV_DOS_PATH_SIZE];
static char last_found_sig_name[64];

static int run_interactive_menu(void)
{
    int choice;
    char path_buf[KAV_DOS_PATH_SIZE];

    for (;;) {
        choice = show_main_menu();
        switch (choice) {
            case '1':
                kav_debug_log("MENU_CHOICE", 1, "A:\\");
                scan_path_interactive("A:\\");
                kav_ui_menu_refresh();
                break;
            case '2':
                kav_debug_log("MENU_CHOICE", 2, "B:\\");
                scan_path_interactive("B:\\");
                kav_ui_menu_refresh();
                break;
            case '3':
                kav_debug_log("MENU_CHOICE", 3, "C:\\");
                scan_path_interactive("C:\\");
                kav_ui_menu_refresh();
                break;
            case '4':
                kav_debug_log("MENU_CHOICE", 4, "MANUAL");
                if (kav_ui_prompt_path(path_buf, sizeof(path_buf))) {
                    scan_path_interactive(path_buf);
                }
                kav_ui_menu_refresh();
                break;
            case '0':
            case 'Q':
            case 'q':
            case 27:
                kav_debug_log("MENU_EXIT", choice, "ESC/Q/q/0");
                kav_ui_restore_screen();
                restore_int24();
                cleanup_database_memory();
                return 0;
            default:
                break;
        }
    }
}

void scan_drive(const char *drive)
{
    (void)drive;
}

void scan_manual_path(const char *path)
{
    (void)path;
}

static int load_database_file(const char *path);
static int load_default_database(void);
static void play_scan_complete_sound(void);
static void print_scan_report(const KavDosScanState *state);
static int scan_directory(const char *root_path, KavDosScanState *state,
                          unsigned long total_sigs);

static int bios_floppy_check(unsigned char drive_dl, const char *detail)
{
    union REGS regs;
    struct SREGS sregs;
    static unsigned char sector_buf[512];
    char log_msg[160];
    int retry;
    int read_ok;

    /* BIOS Disk Reset (INT 13h, AH=00h) */
    memset(&regs, 0, sizeof(regs));
    regs.h.ah = 0x00;
    regs.h.dl = drive_dl;
    sprintf(log_msg, "%s AH=00 DL=%02X", detail, (int)drive_dl);
    kav_debug_log("BIOS_RESET_BEGIN", 0x00, log_msg);
    int86(0x13, &regs, &regs);
    sprintf(log_msg, "%s AH=%02X AL=%02X CF=%u", detail,
            (int)regs.h.ah, (int)regs.h.al, (unsigned int)regs.x.cflag);
    kav_debug_log("BIOS_RESET_END", (int)regs.h.ah, log_msg);

    /* BIOS Disk Status (INT 13h, AH=01h) */
    memset(&regs, 0, sizeof(regs));
    regs.h.ah = 0x01;
    regs.h.dl = drive_dl;
    sprintf(log_msg, "%s AH=01 DL=%02X", detail, (int)drive_dl);
    kav_debug_log("BIOS_STATUS_BEGIN", 0x01, log_msg);
    int86(0x13, &regs, &regs);
    sprintf(log_msg, "%s AH=%02X AL=%02X CF=%u", detail,
            (int)regs.h.ah, (int)regs.h.al, (unsigned int)regs.x.cflag);
    kav_debug_log("BIOS_STATUS_END", (int)regs.h.ah, log_msg);

    if (regs.h.ah != 0x00) {
        return 0;
    }

    /* BIOS Disk Read Sectors (INT 13h, AH=02h) mit kurzem Retry bei 06h (Media Change) */
    read_ok = 0;
    for (retry = 0; retry < 3; ++retry) {
        memset(&regs, 0, sizeof(regs));
        memset(&sregs, 0, sizeof(sregs));
        regs.h.ah = 0x02;
        regs.h.al = 0x01;
        regs.h.ch = 0x00;
        regs.h.cl = 0x01;
        regs.h.dh = 0x00;
        regs.h.dl = drive_dl;
        regs.x.bx = FP_OFF(sector_buf);
        sregs.es = FP_SEG(sector_buf);
        sprintf(log_msg, "%s AH=02 AL=01 CH=00 CL=01 DH=00 DL=%02X ES:BX=%04X:%04X",
                detail, (int)drive_dl,
                (unsigned int)FP_SEG(sector_buf),
                (unsigned int)FP_OFF(sector_buf));
        kav_debug_log("READ_SECTOR_BEGIN", 0x02, log_msg);
        int86x(0x13, &regs, &regs, &sregs);
        sprintf(log_msg, "%s AH=%02X AL=%02X CF=%u", detail,
                (int)regs.h.ah, (int)regs.h.al, (unsigned int)regs.x.cflag);
        kav_debug_log("READ_SECTOR_END", (int)regs.h.ah, log_msg);

        if (regs.h.ah == 0x00) {
            read_ok = 1;
            break;
        }
        if (regs.h.ah == 0x06) {
            /* Media Change: kurzer Reset und Wiederholung */
            memset(&regs, 0, sizeof(regs));
            regs.h.ah = 0x00;
            regs.h.dl = drive_dl;
            sprintf(log_msg, "%s AH=00 (media change retry) DL=%02X", detail,
                    (int)drive_dl);
            kav_debug_log("BIOS_RESET_BEGIN", 0x00, log_msg);
            int86(0x13, &regs, &regs);
            sprintf(log_msg, "%s AH=%02X AL=%02X CF=%u", detail,
                    (int)regs.h.ah, (int)regs.h.al, (unsigned int)regs.x.cflag);
            kav_debug_log("BIOS_RESET_END", (int)regs.h.ah, log_msg);
            continue;
        }
        /* Andere Fehler: sofort abbrechen */
        break;
    }

    if (!read_ok) {
        return 0;
    }
    return 1;
}

static int check_drive_ready(const char *path)
{
    struct find_t entry;
    unsigned int attributes;
    int result;
    char test_path[KAV_DOS_PATH_SIZE];
    char drive_letter;
    unsigned char bios_dl;
    union REGS regs;

    drive_letter = 'C';
    if (path != NULL && path[0] != '\0' && path[1] == ':') {
        drive_letter = path[0];
        if (drive_letter >= 'a' && drive_letter <= 'z') {
            drive_letter = (char)(drive_letter - 'a' + 'A');
        }
    }

    if (drive_letter != 'A' && drive_letter != 'B') {
        return 1;
    }

    test_path[0] = drive_letter;
    test_path[1] = ':';
    test_path[2] = '\\';
    test_path[3] = '*';
    test_path[4] = '.';
    test_path[5] = '*';
    test_path[6] = '\0';

    kav_debug_log("DRIVE_CHECK_BEGIN", (int)drive_letter, test_path);

    /* BIOS-Equipment-Word (INT 11h): Bit 0 = Diskettenlaufwerk(e) vorhanden */
    memset(&regs, 0, sizeof(regs));
    int86(0x11, &regs, &regs);
    if ((regs.x.ax & 0x0001U) == 0U) {
        kav_debug_log("BIOS_NO_FLOPPY", (int)regs.x.ax, test_path);
        return 0;
    }

    bios_dl = (drive_letter == 'A') ? 0x00U : 0x01U;
    if (!bios_floppy_check(bios_dl, test_path)) {
        kav_debug_log("BIOS_FLOPPY_NOT_READY", (int)bios_dl, test_path);
        return 0;
    }

    int24_triggered = 0;
    attributes = _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM |
        _A_ARCH | _A_SUBDIR;
    {
        char log_msg[80];
        sprintf(log_msg, "%s", test_path);
        kav_debug_log("DOS_FINDFIRST_BEGIN", 0, log_msg);
    }
    result = _dos_findfirst(test_path, attributes, &entry);
    {
        char log_msg[80];
        sprintf(log_msg, "%s", test_path);
        kav_debug_log("DOS_FINDFIRST_END", result, log_msg);
    }

    if (int24_triggered) {
        kav_debug_log("INT24_DRIVE_NOT_READY", result, test_path);
        return 0;
    }
    if (result == 0) {
        kav_debug_log("DRIVE_READY", 0, test_path);
        return 1;
    }
    if (result == 2) {
        kav_debug_log("DRIVE_READY_EMPTY", 2, test_path);
        return 1;
    }
    kav_debug_log("DRIVE_NOT_READY", result, test_path);
    return 0;
}

static void scan_path_interactive(const char *path)
{
    int load_result;
    char root_path[KAV_DOS_PATH_SIZE];
    char drive_letter;
    char drive_letter_str[4];
    int drive_ready;
    int user_confirmed;
    char err_msg[128];

    if (_fullpath(root_path, path, sizeof(root_path)) == NULL) {
        kav_ui_show_result("FEHLER", "Ungueltiger Pfad.", "Taste druecken...");
        return;
    }

    if (default_database_path[0] == '\0') {
        signature_count = 0;
        signature_date[0] = '\0';
        file_date[0] = '\0';

        kav_ui_update_progress(0, 0, 0, 0, "Lade Datenbank...", root_path);
        load_result = load_default_database();

        if (load_result != 0) {
            kav_ui_show_result("FEHLER", "Datenbank konnte nicht geladen werden.",
                               "Taste druecken...");
            return;
        }

        if (signature_count == 0) {
            kav_ui_show_result("FEHLER", "Keine Signaturen gefunden.",
                               "Taste druecken...");
            return;
        }
        kav_ui_set_database_line(default_database_path,
                                 database_in_xms ? 1 : 0,
                                 signature_count);
    } else {
        kav_ui_update_progress(0, 0, 0, 0, "Datenbank bereits geladen.", root_path);
        kav_ui_set_database_line(default_database_path,
                                 database_in_xms ? 1 : 0,
                                 signature_count);
    }

    drive_letter = 'C';
    if (path != NULL && path[0] != '\0' && path[1] == ':') {
        drive_letter = path[0];
        if (drive_letter >= 'a' && drive_letter <= 'z') {
            drive_letter = (char)(drive_letter - 'a' + 'A');
        }
    }

    drive_ready = check_drive_ready(path);
    if (!drive_ready) {
        sprintf(err_msg, "Laufwerk %c: nicht bereit (keine Diskette eingelegt)",
                drive_letter);
        kav_debug_log("DRIVE_NOT_READY_BEFORE_SCAN", -1, err_msg);
        kav_ui_show_result("FEHLER", err_msg, "Taste druecken...");
        return;
    }

    drive_letter_str[0] = drive_letter;
    drive_letter_str[1] = ':';
    drive_letter_str[2] = '\0';

    user_confirmed = kav_ui_confirm_scan(drive_letter_str);
    if (!user_confirmed) {
        kav_debug_log("SCAN_CONFIRM_CANCEL", (int)drive_letter, root_path);
        return;
    }

    kav_debug_log("DRIVE_READY_BEFORE_SCAN", 1, root_path);

    memset(&scan_state, 0, sizeof(scan_state));
    kav_ui_open_scan_window();
    kav_ui_update_progress(0, 0, 0, 0, "Scan laeuft... (ESC = Abbruch)", root_path);
    scan_directory(root_path, &scan_state, signature_count);

    play_scan_complete_sound();

    if (scan_state.cancelled) {
        kav_ui_show_result("ABGEBROCHEN", "Scan durch Benutzer unterbrochen.",
                           "Taste druecken...");
    } else {
        char line1[80];
        char line2[80];
        sprintf(line1, "Geprueft: %lu, Funde: %lu",
                scan_state.files_checked, scan_state.findings);
        sprintf(line2, "Uebersprungen: %lu. Scan %s.",
                scan_state.files_skipped,
                scan_state.failed ? "mit Fehlern beendet" : "beendet");
        kav_ui_show_result("SCAN ABGESCHLOSSEN", line1, line2);
    }
}

#define KAV_DOS_SCAN_CANCELLED (-2)
#define KAV_DOS_DIR_UNOPENED 0
#define KAV_DOS_DIR_OPEN 1
#define KAV_DOS_DIR_DONE 2

typedef struct KavDosDirectoryFrame {
    char path[KAV_DOS_PATH_SIZE];
    struct find_t entry;
    int status;
} KavDosDirectoryFrame;

static KavDosDirectoryFrame directory_stack[KAV_DOS_MAX_DEPTH + 1];
static unsigned char database_buffer[KAV_DOS_DATABASE_BUFFER_SIZE];
static unsigned char scan_buffer[KAV_DOS_SCAN_BUFFER_SIZE];

typedef struct KavDosLineReader {
    FILE *file;
    unsigned long db_offset;
    unsigned long db_size;
    unsigned int position;
    unsigned int available;
    int eof;
    int source_type;
    int own_file;
} KavDosLineReader;

static int scan_database_file_for_file(const char *file_name,
                                       const char *database_name,
                                       KavDosScanState *state,
                                       unsigned long *file_findings);
static int scan_default_database_for_file(const char *file_name,
                                          KavDosScanState *state,
                                          unsigned long *file_findings);

static int cancel_requested(void)
{
    int ch;
    int ch2;

    if (_kbhit()) {
        ch = _getch();
        if (ch == 0 || ch == 0xE0) {
            ch2 = _getch();
            (void)ch2;
            return 0;
        }
        return (ch == 27 || ch == 'Q' || ch == 'q');
    }
    return 0;
}

static int append_path(char *result, unsigned int result_size,
                       const char *directory, const char *name)
{
    unsigned int directory_length;
    unsigned int name_length;
    int add_separator;

    directory_length = (unsigned int)strlen(directory);
    name_length = (unsigned int)strlen(name);
    add_separator = directory_length > 0 &&
        directory[directory_length - 1] != '\\' &&
        directory[directory_length - 1] != '/';

    if (directory_length + name_length + add_separator + 1 > result_size) {
        return 0;
    }

    memcpy(result, directory, directory_length);
    if (add_separator) {
        result[directory_length++] = '\\';
    }
    memcpy(result + directory_length, name, name_length + 1);
    return 1;
}

static void copy_report_text(char *destination, unsigned int capacity,
                             const char *source)
{
    unsigned int length;

    length = 0;
    while (length + 1U < capacity && source[length] != '\0') {
        destination[length] = source[length];
        ++length;
    }
    destination[length] = '\0';
}

static void record_dos_finding(KavDosScanState *state, const char *file_name,
                               const char *signature_name)
{
    KavDosFinding *finding;

    if (state->report_finding_count >= KAV_DOS_REPORT_FINDINGS) {
        state->report_truncated = 1;
        return;
    }
    finding = &state->report_findings[state->report_finding_count++];
    copy_report_text(finding->file_name, sizeof(finding->file_name),
                     file_name);
    copy_report_text(finding->signature_name,
                     sizeof(finding->signature_name), signature_name);
}

static void increment_skipped(KavDosScanState *state)
{
    if (state->files_skipped != 0xffffffffUL) {
        ++state->files_skipped;
    }
}

static void add_file_findings(KavDosScanState *state,
                              unsigned long file_findings)
{
    if (state->findings <= 0xffffffffUL - file_findings) {
        state->findings += file_findings;
    } else {
        state->findings = 0xffffffffUL;
        state->failed = 1;
    }
}

static int next_database_character(KavDosLineReader *reader)
{
    size_t count;
    unsigned long remaining;
    unsigned long move_len;
    void __far *src_ptr;

    if (reader->position < reader->available) {
        return database_buffer[reader->position++];
    }

    if (reader->eof) {
        return -1;
    }

    reader->position = 0;
    reader->available = 0;

    if (reader->source_type == 1) {
        if (ram_db_buf == NULL || reader->db_offset >= ram_db_size) {
            reader->eof = 1;
            return -1;
        }
        remaining = ram_db_size - reader->db_offset;
        count = sizeof(database_buffer);
        if ((unsigned long)count > remaining) {
            count = (size_t)remaining;
        }
        memcpy(database_buffer, ram_db_buf + reader->db_offset, count);
        reader->db_offset += (unsigned long)count;
        reader->available = (unsigned int)count;
        return database_buffer[reader->position++];
    } else if (reader->source_type == 2) {
        if (xms_db_handle == 0UL || reader->db_offset >= xms_db_size) {
            reader->eof = 1;
            return -1;
        }
        remaining = xms_db_size - reader->db_offset;
        count = sizeof(database_buffer);
        if ((unsigned long)count > remaining) {
            count = (size_t)remaining;
        }
        move_len = (unsigned long)count;
        if ((move_len & 1UL) != 0UL) {
            move_len++;
        }
        src_ptr = MK_FP((unsigned short)((reader->db_offset >> 16) & 0xFFFFU),
                         (unsigned short)(reader->db_offset & 0xFFFFU));
        if (!xms_move_to(database_buffer, 0UL, src_ptr, xms_db_handle, move_len)) {
            kav_debug_log("XMS_READ", -1, "xms move failed");
            reader->eof = 1;
            return -2;
        }
        reader->db_offset += (unsigned long)count;
        reader->available = (unsigned int)count;
        return database_buffer[reader->position++];
    } else {
        if (reader->file == NULL) {
            reader->eof = 1;
            return -1;
        }
        count = fread(database_buffer, 1, sizeof(database_buffer), reader->file);
        reader->available = (unsigned int)count;
        if (count == 0) {
            reader->eof = 1;
            if (ferror(reader->file)) {
                kav_debug_log("DB_READ", -2, "read error");
                return -2;
            }
            return -1;
        }
        return database_buffer[reader->position++];
    }
}

static int init_database_reader(KavDosLineReader *reader, const char *database_name)
{
    reader->file = NULL;
    reader->db_offset = 0UL;
    reader->db_size = 0UL;
    reader->position = 0U;
    reader->available = 0U;
    reader->eof = 0;
    reader->source_type = 0;
    reader->own_file = 0;

    if (database_name != NULL && default_database_path[0] != '\0' &&
        _stricmp(database_name, default_database_path) == 0) {
        if (database_in_xms && xms_db_handle != 0UL) {
            reader->source_type = 2;
            reader->db_size = xms_db_size;
            return 0;
        }
        if (database_in_ram && ram_db_buf != NULL) {
            reader->source_type = 1;
            reader->db_size = ram_db_size;
            return 0;
        }
    }

    if (database_name != NULL) {
        reader->file = fopen(database_name, "rb");
        if (reader->file == NULL) {
            return -1;
        }
        reader->own_file = 1;
        return 0;
    }

    return -1;
}

static void close_database_reader(KavDosLineReader *reader)
{
    if (reader->source_type == 0 && reader->own_file && reader->file != NULL) {
        fclose(reader->file);
        reader->file = NULL;
        reader->own_file = 0;
    }
}

static int read_database_line(KavDosLineReader *reader, char *line,
                              unsigned int line_size)
{
    unsigned int length;
    unsigned int characters;
    int character;
    int too_long;
    int read_status;

    length = 0;
    characters = 0;
    too_long = 0;
    for (;;) {
        if ((characters & 0x7fU) == 0 && cancel_requested()) {
            kav_debug_log("DB_READ", KAV_DOS_SCAN_CANCELLED, "abort");
            return KAV_DOS_SCAN_CANCELLED;
        }
        read_status = next_database_character(reader);
        if (read_status < 0) {
            if (read_status == -2) {
                return -1;
            }
            if (length == 0 && !too_long) {
                return 0;
            }
            break;
        }
        character = read_status;
        characters++;
        if (character == '\n') {
            break;
        }
        if (length + 1 < line_size) {
            line[length++] = (char)character;
        } else {
            too_long = 1;
        }
    }

    if (too_long) {
        kav_debug_log("DB_READ", -1, "line too long");
        return -1;
    }
    if (length > 0 && line[length - 1] == '\r') {
        length--;
    }
    line[length] = '\0';
    return 1;
}

static int file_has_signature(FILE *file, const char *file_name,
                              const KavSignature *signature)
{
    unsigned int prefix[KAV_SIGNATURE_SIZE];
    unsigned int matched;
    size_t count;

    if (fseek(file, 0, SEEK_SET) != 0) {
        kav_debug_log("SCAN_READ", -1, file_name);
        printf("Lesefehler: %s\n", file_name);
        return -1;
    }

    kav_build_prefix(signature, prefix);
    matched = 0;
    for (;;) {
        if (cancel_requested()) {
            return KAV_DOS_SCAN_CANCELLED;
        }
        count = fread(scan_buffer, 1, sizeof(scan_buffer), file);
        if (kav_match_chunk(signature, prefix, &matched, scan_buffer,
                            (unsigned int)count)) {
            return 1;
        }
        if (count < sizeof(scan_buffer)) {
            if (ferror(file)) {
                kav_debug_log("SCAN_READ", -1, file_name);
                printf("Lesefehler: %s\n", file_name);
                return -1;
            }
            break;
        }
    }

    return 0;
}

static int scan_file(const char *file_name, KavDosScanState *state,
                     unsigned long *file_findings)
{
    *file_findings = 0;
    if (state->database_name != NULL) {
        return scan_database_file_for_file(file_name, state->database_name,
                                           state, file_findings);
    }
    return scan_default_database_for_file(file_name, state, file_findings);
}

static int parse_date_comment(const char *line, char date[11])
{
    static const unsigned char month_days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    unsigned int index;
    unsigned int year;
    unsigned int month;
    unsigned int day;
    unsigned int maximum_day;
    const char *value;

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

static void get_file_date(const char *path, char date[11])
{
    struct stat status;
    struct tm *modified;

    if (stat(path, &status) != 0) {
        return;
    }
    modified = localtime(&status.st_mtime);
    if (modified == NULL) {
        return;
    }
    sprintf(date, "%04d-%02d-%02d", modified->tm_year + 1900,
            modified->tm_mon + 1, modified->tm_mday);
}

static int load_database_file(const char *database_name)
{
    KavDosLineReader reader;
    char line[KAV_DOS_LINE_SIZE];
    char current_date[11];
    KavSignature signature;
    unsigned long line_number;
    int line_result;
    int parsed;

    if (init_database_reader(&reader, database_name) != 0) {
        printf("Signaturdatei nicht lesbar: %s (errno %d)\n",
               database_name, errno);
        return -1;
    }
    current_date[0] = '\0';
    get_file_date(database_name, current_date);
    keep_latest_date(file_date, current_date);
    line_number = 0;
    while ((line_result = read_database_line(&reader, line,
                                              sizeof(line))) > 0) {
        line_number++;
        if (line[0] == '#') {
            parsed = parse_date_comment(line, current_date);
            if (parsed < 0) {
                printf("%s:%lu: ungueltiges Datenbank-Datum\n",
                       database_name, line_number);
                close_database_reader(&reader);
                return -1;
            }
            if (parsed > 0) {
                keep_latest_date(signature_date, current_date);
            }
            continue;
        }
        parsed = kav_parse_signature(line, &signature);
        if (parsed < 0) {
            printf("%s:%lu: ungueltige Signaturzeile\n",
                   database_name, line_number);
            close_database_reader(&reader);
            return -1;
        }
        if (parsed > 0) {
            if (signature_count >= KAV_DOS_MAX_SIGNATURES) {
                printf("Limit von %u Signaturen ueberschritten.\n",
                       KAV_DOS_MAX_SIGNATURES);
                close_database_reader(&reader);
                return -1;
            }
            ++signature_count;
        }
    }
    close_database_reader(&reader);
    if (line_result == KAV_DOS_SCAN_CANCELLED) {
        return KAV_DOS_SCAN_CANCELLED;
    }
    if (line_result < 0) {
        if (reader.source_type == 0 && reader.file != NULL && ferror(reader.file)) {
            printf("%s: Lesefehler in Signaturdatei.\n", database_name);
        } else {
            printf("%s: Signaturzeile ist zu lang.\n", database_name);
        }
        return -1;
    }
    return 0;
}

static int load_default_database(void)
{
    struct find_t entry;
    char cand_prog_kavdos[KAV_DOS_PATH_SIZE];
    char cand_prog_testdos[KAV_DOS_PATH_SIZE];
    char cand_drive_kavdos[KAV_DOS_PATH_SIZE];
    char cand_drive_testdos[KAV_DOS_PATH_SIZE];
    char cand_rel_kavdos1[] = "VIRENDB\\KAVDOS.DAT";
    char cand_rel_kavdos2[] = "..\\VIRENDB\\KAVDOS.DAT";
    char cand_rel_kavdos3[] = "..\\..\\VIRENDB\\KAVDOS.DAT";
    char cand_rel_testdos1[] = "VIRENDB\\TESTDOS.DAT";
    char cand_rel_testdos2[] = "..\\VIRENDB\\TESTDOS.DAT";
    char cand_rel_testdos3[] = "..\\..\\VIRENDB\\TESTDOS.DAT";
    const char *candidates[10];
    const char *relative_path;
    unsigned int attributes;
    unsigned int cand_count;
    unsigned int i;
    int find_result;
    unsigned drive_num;
    char drive_letter;

    attributes = _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH;
    default_database_path[0] = '\0';
    relative_path = NULL;
    find_result = 0;
    cand_count = 0U;

    if (program_dir[0] != '\0') {
        if (append_path(cand_prog_kavdos, sizeof(cand_prog_kavdos),
                        program_dir, "KAVDOS.DAT")) {
            candidates[cand_count++] = cand_prog_kavdos;
        }
        if (append_path(cand_prog_testdos, sizeof(cand_prog_testdos),
                        program_dir, "TESTDOS.DAT")) {
            candidates[cand_count++] = cand_prog_testdos;
        }
    }

    _dos_getdrive(&drive_num);
    if (drive_num >= 1 && drive_num <= 26) {
        drive_letter = (char)('A' + drive_num - 1);
        sprintf(cand_drive_kavdos, "%c:\\VIRENDB\\KAVDOS.DAT", drive_letter);
        candidates[cand_count++] = cand_drive_kavdos;
        sprintf(cand_drive_testdos, "%c:\\VIRENDB\\TESTDOS.DAT", drive_letter);
        candidates[cand_count++] = cand_drive_testdos;
    }

    candidates[cand_count++] = cand_rel_kavdos1;
    candidates[cand_count++] = cand_rel_kavdos2;
    candidates[cand_count++] = cand_rel_kavdos3;
    candidates[cand_count++] = cand_rel_testdos1;
    candidates[cand_count++] = cand_rel_testdos2;
    candidates[cand_count++] = cand_rel_testdos3;

    for (i = 0U; i < cand_count; ++i) {
        find_result = _dos_findfirst(candidates[i], attributes, &entry);
        if (find_result == 0 && (entry.attrib & _A_SUBDIR) == 0) {
            relative_path = candidates[i];
            break;
        }
    }
    if (relative_path == NULL) {
        kav_debug_log("DB_NOT_FOUND", find_result, NULL);
        printf("KAVDOS.DAT/TESTDOS.DAT nicht gefunden (DOS-Fehler %d).\n",
               find_result);
        return -1;
    }
    if (_fullpath(default_database_path, relative_path,
                  sizeof(default_database_path)) == NULL) {
        printf("VIRENDB\\KAVDOS.DAT: Pfad ist zu lang.\n");
        return -1;
    }
    printf("Verwende Signaturdatenbank: %s\n", default_database_path);
    database_in_xms = 0;
    database_in_ram = 0;
    if (xms_available) {
        kav_debug_log("XMS_DETECT_OK", 1, default_database_path);
        if (load_database_to_xms(default_database_path) == 0) {
            database_in_xms = 1;
        } else {
            kav_debug_log("XMS_LOAD_FAIL", -1, default_database_path);
        }
    } else {
        kav_debug_log("XMS_DETECT_NONE", 0, default_database_path);
    }
    if (!database_in_xms) {
        kav_debug_log("RAM_LOAD_BEGIN", 0, default_database_path);
        if (load_database_to_ram(default_database_path) == 0) {
            database_in_ram = 1;
            kav_debug_log("RAM_LOAD_OK", 0, default_database_path);
        } else {
            kav_debug_log("RAM_LOAD_FAIL", -1, default_database_path);
        }
    }
    {
        int _ldb_result;
        kav_debug_log("DB_PARSE_BEGIN", 0, default_database_path);
        _ldb_result = load_database_file(default_database_path);
        if (_ldb_result != 0) {
            kav_debug_log("DB_LOAD_FAIL", _ldb_result, default_database_path);
        } else {
            kav_debug_log("DB_PARSE_OK", 0, default_database_path);
            kav_debug_log("DB_LOAD_OK", 0, default_database_path);
        }
        kav_debug_log("MENU_ENTER", 0, default_database_path);
        return _ldb_result;
    }
}

static int scan_database_file_for_file(const char *file_name,
                                       const char *database_name,
                                       KavDosScanState *state,
                                       unsigned long *file_findings)
{
    FILE *target;
    KavDosLineReader reader;
    char line[KAV_DOS_LINE_SIZE];
    char date[11];
    KavSignature signature;
    unsigned long line_number;
    int line_result;
    int parsed;
    int found;

    target = fopen(file_name, "rb");
    if (target == NULL) {
        printf("Fehler beim Oeffnen: %s (errno %d)\n", file_name, errno);
        return -1;
    }
    if (init_database_reader(&reader, database_name) != 0) {
        printf("Signaturdatei nicht lesbar: %s (errno %d)\n",
               database_name, errno);
        fclose(target);
        return -1;
    }
    line_number = 0;
    while ((line_result = read_database_line(&reader, line,
                                              sizeof(line))) > 0) {
        ++line_number;
        if (line[0] == '#') {
            if (parse_date_comment(line, date) < 0) {
                printf("%s:%lu: ungueltiges Datenbank-Datum\n",
                       database_name, line_number);
                close_database_reader(&reader);
                fclose(target);
                return -1;
            }
            continue;
        }
        parsed = kav_parse_signature(line, &signature);
        if (parsed < 0) {
            printf("%s:%lu: ungueltige Signaturzeile\n",
                   database_name, line_number);
            close_database_reader(&reader);
            fclose(target);
            return -1;
        }
        if (parsed == 0) {
            continue;
        }
        found = file_has_signature(target, file_name, &signature);
        if (found == KAV_DOS_SCAN_CANCELLED) {
            close_database_reader(&reader);
            fclose(target);
            return KAV_DOS_SCAN_CANCELLED;
        }
        if (found < 0) {
            close_database_reader(&reader);
            fclose(target);
            return -1;
        }
        if (found > 0) {
            ++(*file_findings);
            strncpy(last_found_sig_name, signature.name,
                    sizeof(last_found_sig_name) - 1);
            last_found_sig_name[sizeof(last_found_sig_name) - 1] = '\0';
            record_dos_finding(state, file_name, signature.name);
        }
    }
    close_database_reader(&reader);
    if (line_result == KAV_DOS_SCAN_CANCELLED) {
        fclose(target);
        return KAV_DOS_SCAN_CANCELLED;
    }
    if (line_result < 0) {
        if (reader.source_type == 0 && reader.file != NULL && ferror(reader.file)) {
            printf("%s: Lesefehler in Signaturdatei.\n", database_name);
        } else {
            printf("%s: Signaturzeile ist zu lang.\n", database_name);
        }
        fclose(target);
        return -1;
    }
    if (fclose(target) != 0) {
        printf("%s: Fehler beim Schliessen der Zieldatei (errno %d).\n",
               file_name, errno);
    }
    return 0;
}

static int scan_default_database_for_file(const char *file_name,
                                          KavDosScanState *state,
                                          unsigned long *file_findings)
{
    if (default_database_path[0] == '\0') {
        printf("Signaturdatenbank-Pfad ist ungueltig.\n");
        return -1;
    }
    return scan_database_file_for_file(file_name, default_database_path,
                                       state, file_findings);
}

static int scan_directory(const char *root_path, KavDosScanState *state,
                          unsigned long total_sigs)
{
    char search_pattern[KAV_DOS_PATH_SIZE];
    char child_path[KAV_DOS_PATH_SIZE];
    char entry_name[13];
    char status_line[200];
    KavDosDirectoryFrame *frame;
    unsigned long file_findings;
    unsigned int attributes;
    unsigned int depth;
    unsigned int entry_attributes;
    int result;
    int find_result;
    unsigned int percent;
    char drive_letter;
    char drive_err_msg[128];

    (void)total_sigs;

    if (strlen(root_path) >= sizeof(directory_stack[0].path)) {
        printf("Pfad zu lang: %s\n", root_path);
        state->failed = 1;
        return -1;
    }
    strcpy(directory_stack[0].path, root_path);
    directory_stack[0].status = KAV_DOS_DIR_UNOPENED;
    depth = 0;

    attributes = _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM |
        _A_ARCH | _A_SUBDIR;

    for (;;) {
        if (state->cancelled) {
            return 0;
        }
        if (cancel_requested()) {
            state->cancelled = 1;
            return 0;
        }

        frame = &directory_stack[depth];
        if (frame->status == KAV_DOS_DIR_DONE) {
            if (depth == 0) {
                percent = 100U;
                kav_ui_update_progress(percent,
                                       state->files_checked,
                                       state->findings,
                                       state->files_skipped,
                                       NULL,
                                       root_path);
                return state->failed ? -1 : 0;
            }
            depth--;
            continue;
        }
        if (frame->status == KAV_DOS_DIR_UNOPENED) {
            if (!append_path(search_pattern, sizeof(search_pattern),
                             frame->path, "*.*")) {
                printf("Pfad zu lang: %s\n", frame->path);
                state->failed = 1;
                frame->status = KAV_DOS_DIR_DONE;
                continue;
            }
            int24_triggered = 0;
            find_result = _dos_findfirst(search_pattern, attributes,
                                         &frame->entry);
            if (int24_triggered) {
                find_result = -24;
            }
            if (find_result == 2) {
                frame->status = KAV_DOS_DIR_DONE;
                continue;
            }
            if (find_result != 0) {
                kav_debug_log("SCAN_DIR", find_result, frame->path);

                drive_letter = 'C';
                if (frame->path[0] != '\0' && frame->path[1] == ':') {
                    drive_letter = frame->path[0];
                }
                if (drive_letter >= 'a' && drive_letter <= 'z') {
                    drive_letter = (char)(drive_letter - 'a' + 'A');
                }

                if (drive_letter == 'A' || drive_letter == 'B') {
                    sprintf(drive_err_msg,
                            "Laufwerk %c: nicht bereit (keine Diskette eingelegt)",
                            drive_letter);
                } else {
                    sprintf(drive_err_msg,
                            "Laufwerk %c: nicht bereit oder Zugriff verweigert",
                            drive_letter);
                }

                kav_debug_log("DRIVE_NOT_READY", find_result, drive_err_msg);
                if (depth == 0) {
                    kav_ui_show_result("FEHLER", drive_err_msg, "Taste druecken...");
                } else {
                    printf("%s\n", drive_err_msg);
                }

                state->failed = 1;
                frame->status = KAV_DOS_DIR_DONE;
                continue;
            }
            frame->status = KAV_DOS_DIR_OPEN;
        }

        strcpy(entry_name, frame->entry.name);
        entry_attributes = frame->entry.attrib;
        find_result = _dos_findnext(&frame->entry);
        if (find_result == 18) {
            frame->status = KAV_DOS_DIR_DONE;
        } else if (find_result != 0) {
            kav_debug_log("SCAN_DIR", find_result, frame->path);
            printf("Fehler beim Lesen des Verzeichnisses: %s "
                   "(DOS-Fehler %d)\n", frame->path, find_result);
            state->failed = 1;
            frame->status = KAV_DOS_DIR_DONE;
        }

        if (strcmp(entry_name, ".") == 0 ||
            strcmp(entry_name, "..") == 0) {
            continue;
        }
        if (!append_path(child_path, sizeof(child_path),
                         frame->path, entry_name)) {
            printf("Pfad zu lang, uebersprungen: %s\\%s\n",
                   frame->path, entry_name);
            state->failed = 1;
            if ((entry_attributes & _A_SUBDIR) == 0) {
                increment_skipped(state);
            }
            continue;
        }

        if ((entry_attributes & _A_SUBDIR) != 0) {
            if (depth >= KAV_DOS_MAX_DEPTH) {
                printf("Maximale Verzeichnistiefe ueberschritten: %s\n",
                       child_path);
                state->failed = 1;
                continue;
            }
            depth++;
            strcpy(directory_stack[depth].path, child_path);
            directory_stack[depth].status = KAV_DOS_DIR_UNOPENED;
            continue;
        }

        if ((state->database_name != NULL &&
             _stricmp(child_path, state->database_name) == 0) ||
            (state->database_name == NULL &&
             default_database_path[0] != '\0' &&
             _stricmp(child_path, default_database_path) == 0)) {
            printf("Uebersprungen (Signaturdatei): %s\n", child_path);
            increment_skipped(state);
            continue;
        }
        result = scan_file(child_path, state, &file_findings);
        if (result == KAV_DOS_SCAN_CANCELLED) {
            state->cancelled = 1;
            return 0;
        }
        add_file_findings(state, file_findings);
        if (result < 0) {
            kav_debug_log("SCAN_FILE", result, child_path);
            state->failed = 1;
            increment_skipped(state);
            continue;
        }
        if (state->files_checked != 0xffffffffUL) {
            state->files_checked++;
        } else {
            state->failed = 1;
        }

        if (state->files_checked == 0UL) {
            percent = 0U;
        } else {
            percent = (unsigned int)((state->files_checked * 95UL) /
                                   (state->files_checked + 20UL));
            if (percent > 99U) {
                percent = 99U;
            }
        }
        if (file_findings > 0 || state->files_checked == 1UL ||
            state->files_checked % 10U == 0U) {
            if (file_findings > 0) {
                sprintf(status_line, "FUND: %s [%s]",
                        last_found_sig_name, child_path);
            } else {
                sprintf(status_line, "Scan laeuft... (ESC = Abbruch)");
            }
            kav_ui_update_progress(percent,
                                   state->files_checked,
                                   state->findings,
                                   state->files_skipped,
                                   status_line,
                                   child_path);
        } else {
            kav_ui_update_progress(percent,
                                   state->files_checked,
                                   state->findings,
                                   state->files_skipped,
                                   NULL,
                                   child_path);
        }
    }
}

static void print_scan_report(const KavDosScanState *state)
{
    unsigned int index;

    printf("\nScan %s.\nGepruefte Dateien: %lu\n"
           "Uebersprungene Dateien: %lu\nFunde: %lu\n",
           state->cancelled ? "abgebrochen" :
           (state->failed ? "mit Fehlern beendet" : "abgeschlossen"),
           state->files_checked, state->files_skipped, state->findings);
    if (state->report_finding_count != 0) {
        printf("Funddetails:\n");
        for (index = 0; index < state->report_finding_count; ++index) {
            printf("  %s [%s]\n",
                   state->report_findings[index].file_name,
                   state->report_findings[index].signature_name);
        }
    }
    if (state->report_truncated) {
        printf("  ... weitere Funde nicht aufgelistet.\n");
    }
    if (state->failed) {
        printf("Einige Dateien oder Verzeichnisse konnten nicht geprueft "
               "werden.\n");
    }
}

static void play_scan_complete_sound(void)
{
    sound(880);
    delay(100);
    nosound();
}

int main(int argc, char **argv)
{
    char root_path[KAV_DOS_PATH_SIZE];
    char database_path[KAV_DOS_PATH_SIZE];
    unsigned int root_attributes;
    int load_result;
    KavDosScanState *state;
    const char *last_backslash;
    size_t dir_len;
    FILE *log;

    log = fopen("DEBUG.TXT", "w");
    if (log != NULL) {
        fclose(log);
    }

    printf("KLUTECH ANTIVIR " KAV_VERSION "\n");
    xms_detect();
    install_int24();
    kav_debug_log("START", xms_available ? 1 : 0, "XMS/INT24 init");
    printf("ESC bricht den Scan ab.\n");

    program_dir[0] = '\0';
    last_backslash = strrchr(argv[0], '\\');
    if (last_backslash != NULL) {
        dir_len = (size_t)(last_backslash - argv[0]);
        if (dir_len >= sizeof(program_dir)) {
            dir_len = sizeof(program_dir) - 1;
        }
        memcpy(program_dir, argv[0], dir_len);
        program_dir[dir_len] = '\0';
    }

    signature_count = 0;
    signature_date[0] = '\0';
    file_date[0] = '\0';
    if (load_default_database() == KAV_DOS_SCAN_CANCELLED) {
        kav_debug_log("DB_LOAD", KAV_DOS_SCAN_CANCELLED, default_database_path);
        restore_int24();
        cleanup_database_memory();
        return 2;
    }
    if (signature_date[0] == '\0') {
        keep_latest_date(signature_date, file_date);
    }
    printf("Virendatenbank: %s (%lu Signaturen, Speicher: %s)\n",
           signature_date[0] == '\0' ? "unbekannt" : signature_date,
           signature_count,
           database_in_xms ? "[XMS]" : "[RAM]");
    kav_debug_log("DB_INFO", 0, default_database_path);

    if (argc == 1) {
        kav_ui_set_database_line(default_database_path, database_in_xms,
                                 signature_count);
        kav_debug_log("MENU_START", 0, default_database_path);
        return run_interactive_menu();
    }
    if (argc < 2 || argc > 3) {
        printf("Aufruf: KAVDOS <Verzeichnis> [Signaturdatei.dat]\n");
        restore_int24();
        cleanup_database_memory();
        return 1;
    }
    if (_fullpath(root_path, argv[1], sizeof(root_path)) == NULL ||
        (argc == 3 &&
         _fullpath(database_path, argv[2], sizeof(database_path)) == NULL)) {
        printf("Ungueltiger oder zu langer Pfad.\n");
        restore_int24();
        cleanup_database_memory();
        return 1;
    }
    if (_dos_getfileattr(root_path, &root_attributes) != 0 ||
        (root_attributes & _A_SUBDIR) == 0) {
        printf("Scanpfad ist kein lesbares Verzeichnis: %s\n", root_path);
        restore_int24();
        cleanup_database_memory();
        return 1;
    }
    signature_count = 0;
    signature_date[0] = '\0';
    file_date[0] = '\0';
    if (argc == 3) {
        load_result = load_database_file(database_path);
    } else {
        load_result = load_default_database();
    }
    if (load_result == KAV_DOS_SCAN_CANCELLED) {
        printf("\nDatenbankpruefung abgebrochen.\n");
        restore_int24();
        cleanup_database_memory();
        return 2;
    }
    if (load_result != 0) {
        restore_int24();
        cleanup_database_memory();
        return 1;
    }
    if (signature_count == 0) {
        printf("Signaturdatei enthaelt keine Signaturen.\n");
        restore_int24();
        cleanup_database_memory();
        return 1;
    }
    if (signature_date[0] == '\0') {
        keep_latest_date(signature_date, file_date);
    }
    printf("Virendatenbank: %s (%lu Signaturen, Speicher: %s)\n",
           signature_date[0] == '\0' ? "unbekannt" : signature_date,
           signature_count,
           database_in_xms ? "[XMS]" : "[RAM]");

    state = &scan_state;
    memset(state, 0, sizeof(*state));
    state->database_name = argc == 3 ? database_path : NULL;

    scan_directory(root_path, state, signature_count);
    play_scan_complete_sound();
    print_scan_report(state);

    restore_int24();
    cleanup_database_memory();

    if (state->cancelled) {
        return 2;
    }
    return state->failed ? 1 : 0;
}