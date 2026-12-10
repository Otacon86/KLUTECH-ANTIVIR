#include <string.h>
#include "kav.h"

/* ClamAV-Cache-Freigabe (kein Cache im Win9x-Build) */
void __cdecl kav_free_clamav_cache(void)
{
    /* Keine Aktion erforderlich */
}

/* Z?hlt ClamAV-Signaturen in einer .hdb/.ndb-Datenbank (Stub) */
int __cdecl kav_count_clamav_signatures(const char *database_path,
                                        unsigned long *signature_count,
                                        KavScanProgressCallback progress,
                                        void *context)
{
    (void)database_path;
    (void)progress;
    (void)context;
    if (signature_count != NULL) {
        *signature_count = 0;
    }
    return KAV_SCAN_OK;
}

/* Scannt eine Datei gegen eine .hdb-Signaturdatei (Stub) */
int __cdecl kav_scan_hdb_named(const char *file_name, const char *hdb_path,
                               int *matches, char *matched_name,
                               size_t matched_name_size,
                               KavScanProgressCallback progress, void *context)
{
    (void)file_name;
    (void)hdb_path;
    (void)progress;
    (void)context;
    if (matches != NULL) {
        *matches = 0;
    }
    if (matched_name != NULL && matched_name_size != 0) {
        matched_name[0] = '\0';
    }
    return KAV_SCAN_OK;
}

/* Scannt eine Datei gegen eine .ndb-Signaturdatei (Stub) */
int __cdecl kav_scan_ndb_named(const char *file_name, const char *ndb_path,
                               int *matches, char *matched_name,
                               size_t matched_name_size,
                               KavScanProgressCallback progress, void *context)
{
    (void)file_name;
    (void)ndb_path;
    (void)progress;
    (void)context;
    if (matches != NULL) {
        *matches = 0;
    }
    if (matched_name != NULL && matched_name_size != 0) {
        matched_name[0] = '\0';
    }
    return KAV_SCAN_OK;
}

