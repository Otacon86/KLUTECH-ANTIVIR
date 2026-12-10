#ifndef KAVDOS_H
#define KAVDOS_H

#include "kavsig.h"

#define KAV_DOS_PATH_SIZE 128
#define KAV_DOS_LINE_SIZE 161
#define KAV_DOS_DATABASE_BUFFER_SIZE 4096U
#define KAV_DOS_SCAN_BUFFER_SIZE 16384U
#define KAV_DOS_MAX_SIGNATURES 4096U
#define KAV_DOS_MAX_DEPTH 16
#define KAV_DOS_REPORT_FINDINGS 8

typedef struct KavDosFinding {
    char file_name[KAV_DOS_PATH_SIZE];
    char signature_name[KAV_SIGNATURE_NAME_SIZE];
} KavDosFinding;

typedef struct KavDosScanState {
    const char *database_name;
    unsigned long files_checked;
    unsigned long files_skipped;
    unsigned long findings;
    KavDosFinding report_findings[KAV_DOS_REPORT_FINDINGS];
    unsigned int report_finding_count;
    int report_truncated;
    int cancelled;
    int failed;
} KavDosScanState;

#endif
