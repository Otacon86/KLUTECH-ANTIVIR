#ifndef KAV_H
#define KAV_H

#include <stddef.h>

#if defined(_WIN32) || defined(__NT__) || defined(WIN32)
#include <windows.h>
#else
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
typedef unsigned long DWORD;
typedef void *HINSTANCE;
#endif

#define KAV_VERSION "0.2701"
#define KAV_APP_NAME "Klutech Antivir 2027"
#define KAV_DATABASE_DIR "VIRENDB"
#define KAV_SIGNATURE_SIZE 64U
#define KAV_SIGNATURE_NAME_SIZE 64
#define KAV_MATCH_NAME_SIZE 128

#ifndef KAV_LINE_SIZE
#define KAV_LINE_SIZE 4096U
#endif

#ifndef KAV_IO_SIZE
#define KAV_IO_SIZE 16384U
#endif

#define KAV_SCAN_OK 0
#define KAV_SCAN_ERROR (-1)
#define KAV_SCAN_CANCELLED (-2)

typedef struct KavSignature {
    char name[KAV_SIGNATURE_NAME_SIZE];
    unsigned char bytes[KAV_SIGNATURE_SIZE];
    unsigned int length;
} KavSignature;

typedef struct KavMd5Context {
    unsigned long state[4];
    unsigned long count[2];
    unsigned char buffer[64];
} KavMd5Context;

typedef int (*KavScanProgressCallback)(const char *status,
                                       const char *file_name,
                                       unsigned long current,
                                       unsigned long total,
                                       unsigned long files_checked,
                                       unsigned long matches,
                                       void *context);

typedef void (*KavFindingCallback)(const char *file_name,
                                   const char *signature_name,
                                   void *context);

typedef KavFindingCallback KavScanFindingCallback;

/* Fehlerstatus der Signatur- und Datenbank-Engine */
void __cdecl kav_set_database_error(const char *path, const char *operation,
                                    DWORD error);
const char * __cdecl kav_get_database_error(void);
void __cdecl kav_clear_database_error(void);

/* Speicherverwaltung fuer Signaturen und ClamAV-Cache */
void __cdecl kav_free_signatures(KavSignature *signatures);
void __cdecl kav_free_clamav_cache(void);

/* Signatur-Parsing und Chunk-Matching (aus KAVSIG.C) */
int kav_parse_signature(const char *line, KavSignature *signature);
void kav_build_prefix(const KavSignature *signature,
                      unsigned int prefix[KAV_SIGNATURE_SIZE]);
int kav_match_chunk(const KavSignature *signature,
                    const unsigned int prefix[KAV_SIGNATURE_SIZE],
                    unsigned int *matched,
                    const unsigned char *buffer,
                    unsigned int count);

/* Laden und Zaehlen von Signaturdatenbanken */
int __cdecl kav_load_default_signatures(KavSignature **signatures,
                                        unsigned long *signature_count,
                                        char database_date[11]);
int __cdecl kav_load_signature_file(const char *database_name,
                                    KavSignature **signatures,
                                    unsigned long *signature_count,
                                    char database_date[11]);
int __cdecl kav_count_clamav_signatures(const char *database_directory,
                                        unsigned long *signature_count,
                                        KavScanProgressCallback callback,
                                        void *context);

/* Datei- und Verzeichnis-Scan (Standard- und ClamAV-Datenbank) */
int __cdecl kav_scan_signature_file(const char *file_name,
                                    const KavSignature *signatures,
                                    unsigned long signature_count,
                                    int *match_count,
                                    char *signature_name,
                                    unsigned int signature_name_size);
int __cdecl kav_scan_signature_directory(
    const char *root_path, const KavSignature *signatures,
    unsigned long signature_count, unsigned long *files_checked,
    unsigned long *match_count, KavScanProgressCallback callback,
    void *callback_context);
int __cdecl kav_scan_signature_directory_ex(
    const char *root_path, const KavSignature *signatures,
    unsigned long signature_count, unsigned long *files_checked,
    unsigned long *match_count, unsigned long *files_skipped,
    KavScanProgressCallback callback, void *callback_context,
    KavScanFindingCallback finding_callback, void *finding_context);
int __cdecl kav_scan_file(const char *file_name, const char *database_name,
                          int *match_count, KavScanProgressCallback callback,
                          void *context);
int __cdecl kav_scan_file_with_name(const char *file_name,
                                    const char *database_name,
                                    int *match_count,
                                    char *signature_name,
                                    unsigned int signature_name_size,
                                    KavScanProgressCallback callback,
                                    void *context);
int __cdecl kav_scan_directory(const char *root_path, const char *database_name,
                               unsigned long *files_checked,
                               unsigned long *match_count,
                               KavScanProgressCallback callback,
                               void *callback_context);
int __cdecl kav_scan_directory_ex(
    const char *root_path, const char *database_name,
    unsigned long *files_checked, unsigned long *match_count,
    unsigned long *files_skipped, KavScanProgressCallback callback,
    void *callback_context, KavScanFindingCallback finding_callback,
    void *finding_context);
int __cdecl kav_scan_hdb(const char *file_name, const char *database_name,
                         int *match_count, KavScanProgressCallback callback,
                         void *context);
int __cdecl kav_scan_hdb_named(const char *file_name, const char *database_name,
                               int *match_count, char *signature_name,
                               unsigned int signature_name_size,
                               KavScanProgressCallback callback, void *context);
int __cdecl kav_scan_ndb(const char *file_name, const char *database_name,
                         int *match_count, KavScanProgressCallback callback,
                         void *context);
int __cdecl kav_scan_ndb_named(const char *file_name, const char *database_name,
                               int *match_count, char *signature_name,
                               unsigned int signature_name_size,
                               KavScanProgressCallback callback, void *context);

/* MD5-Hilfsfunktionen */
void __cdecl kav_md5_init(KavMd5Context *context);
void __cdecl kav_md5_update(KavMd5Context *context,
                            const unsigned char *data,
                            unsigned int length);
void __cdecl kav_md5_final(unsigned char digest[16],
                           KavMd5Context *context);

#if defined(_WIN32) || defined(__NT__) || defined(WIN32)
/* Win32-GUI-Einstiegspunkt aus MAINWIN.C */
int __cdecl kav_ui_run(HINSTANCE instance, int show_command,
                       const char *database_name);
#endif

#endif
