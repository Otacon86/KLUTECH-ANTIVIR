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

/* INT 24h Critical-Error-Handler */
static int (__interrupt __far *old_int24)(void);

/* RAM-Fallback fuer Datenbank (wenn XMS nicht verfuegbar) */
static unsigned char *ram_db_buf = NULL;
static unsigned long ram_db_size = 0;
static int database_in_ram = 0;

static int xms_detect(void)
{
    union REGS regs;
    struct SREGS sregs;

    regs.x.ax = 0x4300;
    int86x(0x2F, &regs, &regs, &sregs);
    if (regs.h.al != 0x80) {
        return 0;
    }
    xms_seg = sregs.es;
    xms_off = regs.x.bx;
    return 1;
}

/* FAR CALL an den XMS-Treiber über push/push/retf */
static void xms_far_call(void)
{
    __asm {
        push    word ptr [xms_off]
        push    word ptr [xms_seg]
        retf
    }
}

static unsigned long xms_alloc(unsigned long kb)
{
    unsigned short handle = 0;
    unsigned char ret_ah = 0;

    __asm {
        push    ds
        push    es
        mov     ax, word ptr [xms_seg]
        mov     es, ax
        mov     ah, 0x09
        mov     dx, word ptr [kb]
        call    xms_far_call
        mov     byte ptr [ret_ah], ah
        mov     word ptr [handle], dx
        pop     es
        pop     ds
    }
    if (ret_ah != 0) {
        return 0UL;
    }
    return (unsigned long)handle;
}

static int xms_lock(unsigned long handle, void __far **ptr)
{
    union REGS regs;
    struct SREGS sregs;
    unsigned long lin = 0;
    unsigned char ret_ah = 0;

    regs.h.ah = 0x0B;
    regs.x.dx = (unsigned int)handle;
    sregs.es = xms_seg;
    int86x(0x2F, &regs, &regs, &sregs);
    /* int86x funktioniert nicht für FAR CALL des XMS-Treibers.
       Daher Inline-Assembler: */
    (void)regs;
    (void)sregs;

    __asm {
        push    ds
        push    es
        mov     ax, word ptr [xms_seg]
        mov     es, ax
        mov     ah, 0x0B
        mov     dx, word ptr [handle]
        call    xms_far_call
        mov     byte ptr [ret_ah], ah
        mov     word ptr [lin], bx
        mov     word ptr [lin+2], dx
        pop     es
        pop     ds
    }
    if (ret_ah != 0) {
        return 0;
    }
    *ptr = MK_FP((unsigned short)((lin >> 16) & 0xFFFFU), (unsigned short)(lin & 0xFFFFU));
    return 1;
}

static void xms_unlock(unsigned long handle)
{
    unsigned char ret_ah = 0;

    __asm {
        push    ds
        push    es
        mov     ax, word ptr [xms_seg]
        mov     es, ax
        mov     ah, 0x0C
        mov     dx, word ptr [handle]
        call    xms_far_call
        mov     byte ptr [ret_ah], ah
        pop     es
        pop     ds
    }
    (void)ret_ah;
}

static void xms_free(unsigned long handle)
{
    unsigned char ret_ah = 0;

    __asm {
        push    ds
        push    es
        mov     ax, word ptr [xms_seg]
        mov     es, ax
        mov     ah, 0x0A
        mov     dx, word ptr [handle]
        call    xms_far_call
        mov     byte ptr [ret_ah], ah
        pop     es
        pop     ds
    }
    (void)ret_ah;
}

typedef struct XMSMoveStruct {
    unsigned long length;
    unsigned long source_handle;
    void __far *source_offset;
    unsigned long dest_handle;
    void __far *dest_offset;
} XMSMoveStruct;

static int xms_move_to(void __far *dest, unsigned long dest_handle,
                       const void __far *src, unsigned long src_handle,
                       unsigned long length)
{
    XMSMoveStruct move;
    unsigned int move_off;
    unsigned char ret_ah = 0;

    move.length = length;
    move.source_handle = src_handle;
    move.source_offset = (void __far *)src;
    move.dest_handle = dest_handle;
    move.dest_offset = dest;
    move_off = (unsigned int)&move;

    __asm {
        push    ds
        push    es
        mov     ax, word ptr [xms_seg]
        mov     es, ax
        mov     ah, 0x03
        mov     si, word ptr [move_off]
        call    xms_far_call
        mov     byte ptr [ret_ah], ah
        pop     es
        pop     ds
    }
    return (ret_ah == 0) ? 1 : 0;
}

static int __interrupt __far int24_handler(void)
{
    /* AL = 3 = "Fail" (Abbruch/Fehler melden, kein Retry/Ignore) */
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

static int load_database_to_xms(const char *path)
{
    FILE *file;
    long file_size;
    unsigned long kb_needed;
    unsigned long handle;
    void __far *ptr;
    unsigned char *conv_buf;
    unsigned long total_read;
    size_t chunk;
    int result = -1;

    file = fopen(path, "rb");
    if (file == NULL) {
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    file_size = ftell(file);
    if (file_size < 0) {
        fclose(file);
        return -1;
    }
    rewind(file);

    kb_needed = (unsigned long)((file_size + 1023L) / 1024L);
    if (kb_needed == 0UL) {
        kb_needed = 1UL;
    }

    if (!xms_available) {
        fclose(file);
        return -1;
    }

    handle = xms_alloc(kb_needed);
    if (handle == 0UL) {
        fclose(file);
        return -1;
    }

    if (!xms_lock(handle, &ptr)) {
        xms_free(handle);
        fclose(file);
        return -1;
    }

    conv_buf = (unsigned char *)malloc((size_t)file_size);
    if (conv_buf == NULL) {
        xms_unlock(handle);
        xms_free(handle);
        fclose(file);
        return -1;
    }

    total_read = 0UL;
    while (total_read < (unsigned long)file_size) {
        chunk = fread(conv_buf + total_read, 1,
                      (size_t)(file_size - total_read), file);
        if (chunk == 0) {
            break;
        }
        total_read += (unsigned long)chunk;
    }
    fclose(file);

    if (total_read < (unsigned long)file_size) {
        free(conv_buf);
        xms_unlock(handle);
        xms_free(handle);
        return -1;
    }

    if (xms_move_to(ptr, handle, conv_buf, 0UL, (unsigned long)file_size)) {
        xms_db_handle = handle;
        xms_db_size = (unsigned long)file_size;
        xms_db_ptr = ptr;
        result = 0;
    } else {
        free(conv_buf);
        xms_unlock(handle);
        xms_free(handle);
    }

    free(conv_buf);
    return result;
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
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    file_size = ftell(file);
    if (file_size < 0) {
        fclose(file);
        return -1;
    }
    rewind(file);

    buf = (unsigned char *)malloc((size_t)file_size);
    if (buf == NULL) {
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
static int database_in_xms;

static int run_interactive_menu(void)
{
    int choice;
    char path_buf[KAV_DOS_PATH_SIZE];

    for (;;) {
        choice = show_main_menu();
        switch (choice) {
            case '1':
                scan_path_interactive("A:\\");
                break;
            case '2':
                scan_path_interactive("B:\\");
                break;
            case '3':
                scan_path_interactive("C:\\");
                break;
            case '4':
                if (kav_ui_prompt_path(path_buf, sizeof(path_buf))) {
                    scan_path_interactive(path_buf);
                }
                break;
            case '0':
            case 27:
                kav_ui_restore_screen();
                return 0;
            default:
                break;
        }
    }
}
void scan_drive(const char *drive)
{
    /* Veraltet, durch scan_path_interactive ersetzt */
    (void)drive;
}

void scan_manual_path(const char *path)
{
    /* Veraltet, durch scan_path_interactive ersetzt */
    (void)path;
}

static int load_database_file(const char *path);
static int load_default_database(void);
static void play_scan_complete_sound(void);
static void print_scan_report(const KavDosScanState *state);
static int scan_directory(const char *root_path, KavDosScanState *state,
                          unsigned long total_sigs);

static void scan_path_interactive(const char *path)
{
    int load_result;
    char root_path[KAV_DOS_PATH_SIZE];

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
        load_result = 0;
        kav_ui_update_progress(0, 0, 0, 0, "Datenbank bereits geladen.", root_path);
        kav_ui_set_database_line(default_database_path,
                                 database_in_xms ? 1 : 0,
                                 signature_count);
    }

    memset(&scan_state, 0, sizeof(scan_state));
    kav_ui_update_progress(0, 0, 0, 0, "Suche...", root_path);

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
    unsigned int position;
    unsigned int available;
    int eof;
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
    if (_kbhit()) {
        return _getch() == 27;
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

    if (reader->position >= reader->available) {
        if (reader->eof) {
            return -1;
        }
        count = fread(database_buffer, 1, sizeof(database_buffer),
                      reader->file);
        reader->position = 0;
        reader->available = (unsigned int)count;
        if (count == 0) {
            reader->eof = 1;
            return ferror(reader->file) ? -2 : -1;
        }
    }
    return database_buffer[reader->position++];
}

static void init_database_reader(KavDosLineReader *reader, FILE *file)
{
    reader->file = file;
    reader->position = 0;
    reader->available = 0;
    reader->eof = 0;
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
    FILE *database;
    KavDosLineReader reader;
    char line[KAV_DOS_LINE_SIZE];
    char current_date[11];
    KavSignature signature;
    unsigned long line_number;
    int line_result;
    int parsed;

    database = fopen(database_name, "rb");
    if (database == NULL) {
        printf("Signaturdatei nicht lesbar: %s (errno %d)\n",
               database_name, errno);
        return -1;
    }
    current_date[0] = '\0';
    get_file_date(database_name, current_date);
    keep_latest_date(file_date, current_date);
    init_database_reader(&reader, database);
    line_number = 0;
    while ((line_result = read_database_line(&reader, line,
                                              sizeof(line))) > 0) {
        line_number++;
        if (line[0] == '#') {
            parsed = parse_date_comment(line, current_date);
            if (parsed < 0) {
                printf("%s:%lu: ungueltiges Datenbank-Datum\n",
                       database_name, line_number);
                fclose(database);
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
            fclose(database);
            return -1;
        }
        if (parsed > 0) {
            if (signature_count >= KAV_DOS_MAX_SIGNATURES) {
                printf("Limit von %u Signaturen ueberschritten.\n",
                       KAV_DOS_MAX_SIGNATURES);
                fclose(database);
                return -1;
            }
            ++signature_count;
        }
    }
    if (line_result == KAV_DOS_SCAN_CANCELLED) {
        fclose(database);
        return KAV_DOS_SCAN_CANCELLED;
    }
    if (line_result < 0) {
        if (ferror(database)) {
            printf("%s: Lesefehler in Signaturdatei.\n", database_name);
        } else {
            printf("%s: Signaturzeile ist zu lang.\n", database_name);
        }
        fclose(database);
        return -1;
    }
    if (fclose(database) != 0) {
        printf("%s: Fehler beim Schliessen der Signaturdatei "
               "(errno %d).\n", database_name, errno);
        return -1;
    }
    return 0;
}

static int load_default_database(void)
{
    struct find_t entry;
    static const char *const candidates[] = {
        "VIRENDB\\KAVDOS.DAT",
        "..\\VIRENDB\\KAVDOS.DAT",
        "..\\..\\VIRENDB\\KAVDOS.DAT"
    };
    const char *relative_path;
    unsigned int attributes;
    unsigned int index;
    int find_result;

    attributes = _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH;
    default_database_path[0] = '\0';
    relative_path = NULL;
    find_result = 0;
    for (index = 0; index < sizeof(candidates) / sizeof(candidates[0]);
         ++index) {
        find_result = _dos_findfirst(candidates[index], attributes, &entry);
        if (find_result == 0 && (entry.attrib & _A_SUBDIR) == 0) {
            relative_path = candidates[index];
            break;
        }
    }
    if (relative_path == NULL) {
        printf("VIRENDB\\KAVDOS.DAT nicht gefunden in einem der Pfade: "
               "VIRENDB\\KAVDOS.DAT, ..\\VIRENDB\\KAVDOS.DAT, "
               "..\\..\\VIRENDB\\KAVDOS.DAT (DOS-Fehler %d).\n",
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
        if (load_database_to_xms(default_database_path) == 0) {
            database_in_xms = 1;
        }
    }
    if (!database_in_xms) {
        if (load_database_to_ram(default_database_path) == 0) {
            database_in_ram = 1;
        }
    }
    return load_database_file(default_database_path);
}

static int scan_database_file_for_file(const char *file_name,
                                       const char *database_name,
                                       KavDosScanState *state,
                                       unsigned long *file_findings)
{
    FILE *database;
    FILE *target;
    KavDosLineReader reader;
    char line[KAV_DOS_LINE_SIZE];
    char date[11];
    KavSignature signature;
    unsigned long line_number;
    int line_result;
    int parsed;
    int found;

    database = fopen(database_name, "rb");
    if (database == NULL) {
        printf("Signaturdatei nicht lesbar: %s (errno %d)\n",
               database_name, errno);
        return -1;
    }
    target = fopen(file_name, "rb");
    if (target == NULL) {
        printf("Fehler beim Oeffnen: %s (errno %d)\n", file_name, errno);
        fclose(database);
        return -1;
    }
    init_database_reader(&reader, database);
    line_number = 0;
    while ((line_result = read_database_line(&reader, line,
                                              sizeof(line))) > 0) {
        ++line_number;
        if (line[0] == '#') {
            if (parse_date_comment(line, date) < 0) {
                printf("%s:%lu: ungueltiges Datenbank-Datum\n",
                       database_name, line_number);
                fclose(target);
                fclose(database);
                return -1;
            }
            continue;
        }
        parsed = kav_parse_signature(line, &signature);
        if (parsed < 0) {
            printf("%s:%lu: ungueltige Signaturzeile\n",
                   database_name, line_number);
            fclose(target);
            fclose(database);
            return -1;
        }
        if (parsed == 0) {
            continue;
        }
        found = file_has_signature(target, file_name, &signature);
        if (found == KAV_DOS_SCAN_CANCELLED) {
            fclose(target);
            fclose(database);
            return KAV_DOS_SCAN_CANCELLED;
        }
        if (found < 0) {
            fclose(target);
            fclose(database);
            return -1;
        }
        if (found > 0) {
            ++(*file_findings);
            printf("FUND: %s  [%s]\n", signature.name, file_name);
            record_dos_finding(state, file_name, signature.name);
        }
    }
    if (line_result == KAV_DOS_SCAN_CANCELLED) {
        fclose(target);
        fclose(database);
        return KAV_DOS_SCAN_CANCELLED;
    }
    if (line_result < 0) {
        if (ferror(database)) {
            printf("%s: Lesefehler in Signaturdatei.\n", database_name);
        } else {
            printf("%s: Signaturzeile ist zu lang.\n", database_name);
        }
        fclose(target);
        fclose(database);
        return -1;
    }
    if (fclose(target) != 0) {
        printf("%s: Fehler beim Schliessen der Zieldatei (errno %d).\n",
               file_name, errno);
    }
    if (fclose(database) != 0) {
        printf("%s: Fehler beim Schliessen der Signaturdatei.\n",
               database_name);
        return -1;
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
    KavDosDirectoryFrame *frame;
    unsigned long file_findings;
    unsigned int attributes;
    unsigned int depth;
    unsigned int entry_attributes;
    int result;
    int find_result;
    unsigned int percent;
    unsigned long checked_plus_skipped;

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
            find_result = _dos_findfirst(search_pattern, attributes,
                                         &frame->entry);
            if (find_result == 2) {
                frame->status = KAV_DOS_DIR_DONE;
                continue;
            }
            if (find_result != 0) {
                printf("Verzeichnis kann nicht gelesen werden: %s "
                       "(DOS-Fehler %d)\n", frame->path, find_result);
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
        printf("Pruefe: %s\n", child_path);
        result = scan_file(child_path, state, &file_findings);
        if (result == KAV_DOS_SCAN_CANCELLED) {
            state->cancelled = 1;
            return 0;
        }
        add_file_findings(state, file_findings);
        if (result < 0) {
            state->failed = 1;
            increment_skipped(state);
            continue;
        }
        if (state->files_checked != 0xffffffffUL) {
            state->files_checked++;
        } else {
            state->failed = 1;
        }
        printf("Dateien: %lu  Funde: %lu\n",
               state->files_checked, state->findings);

        /* Fortschrittsanzeige aktualisieren (keine Division durch Null) */
        checked_plus_skipped = state->files_checked + state->files_skipped;
        percent = checked_plus_skipped == 0UL
            ? 0U
            : (unsigned int)((state->files_checked * 100U) / checked_plus_skipped);
        if (percent > 100U) {
            percent = 100U;
        }
        kav_ui_update_progress(percent,
                               state->files_checked,
                               state->findings,
                               state->files_skipped,
                               "Scanne...",
                               child_path);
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

    printf("KLUTECH ANTIVIR " KAV_VERSION "\n");
    xms_detect();
    install_int24();
    printf("ESC bricht den Scan ab.\n");

    /* Datenbank sofort beim Programmstart laden (XMS mit RAM-Fallback) */
    signature_count = 0;
    signature_date[0] = '\0';
    file_date[0] = '\0';
    if (load_default_database() != 0) {
        printf("Hinweis: Signaturdatenbank konnte nicht geladen werden.\n");
    }
    if (signature_date[0] == '\0') {
        keep_latest_date(signature_date, file_date);
    }
    printf("Virendatenbank: %s (%lu Signaturen, Speicher: %s)\n",
           signature_date[0] == '\0' ? "unbekannt" : signature_date,
           signature_count,
           database_in_xms ? "XMS" : "konventioneller RAM");

    if (argc == 1) {
        kav_ui_set_database_line(default_database_path, database_in_xms,
                                 signature_count);
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return run_interactive_menu();
    }
    if (argc < 2 || argc > 3) {
        printf("Aufruf: KAVDOS <Verzeichnis> [Signaturdatei.dat]\n");
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return 1;
    }
    if (_fullpath(root_path, argv[1], sizeof(root_path)) == NULL ||
        (argc == 3 &&
         _fullpath(database_path, argv[2], sizeof(database_path)) == NULL)) {
        printf("Ungueltiger oder zu langer Pfad.\n");
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return 1;
    }
    if (_dos_getfileattr(root_path, &root_attributes) != 0 ||
        (root_attributes & _A_SUBDIR) == 0) {
        printf("Scanpfad ist kein lesbares Verzeichnis: %s\n", root_path);
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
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
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return 2;
    }
    if (load_result != 0) {
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return 1;
    }
    if (signature_count == 0) {
        printf("Signaturdatei enthaelt keine Signaturen.\n");
        restore_int24();
        if (ram_db_buf != NULL) {
            free(ram_db_buf);
            ram_db_buf = NULL;
        }
        return 1;
    }
    if (signature_date[0] == '\0') {
        keep_latest_date(signature_date, file_date);
    }
    printf("Virendatenbank: %s (%lu Signaturen, Speicher: %s)\n",
           signature_date[0] == '\0' ? "unbekannt" : signature_date,
           signature_count,
           database_in_xms ? "XMS" : "konventioneller RAM");

    state = &scan_state;
    memset(state, 0, sizeof(*state));
    state->database_name = argc == 3 ? database_path : NULL;

    scan_directory(root_path, state, signature_count);
    play_scan_complete_sound();
    print_scan_report(state);

    restore_int24();
    if (ram_db_buf != NULL) {
        free(ram_db_buf);
        ram_db_buf = NULL;
    }

    if (state->cancelled) {
        return 2;
    }
    return state->failed ? 1 : 0;
}

