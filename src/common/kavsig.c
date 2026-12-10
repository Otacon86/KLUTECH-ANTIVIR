#include <string.h>
#include "kav.h"

static int hex_value(int character)
{
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

int kav_parse_signature(const char *line, KavSignature *signature)
{
    const char *separator;
    const char *cursor;
    unsigned int name_length;
    unsigned int byte_count;
    int high;
    int low;

    if (line == NULL || signature == NULL) {
        return -1;
    }
    if (line[0] == '\0' || line[0] == '#') {
        return 0;
    }

    separator = strchr(line, '=');
    if (separator == NULL) {
        return -1;
    }
    name_length = (unsigned int)(separator - line);
    if (name_length == 0 || name_length >= sizeof(signature->name)) {
        return -1;
    }

    cursor = separator + 1;
    byte_count = 0;
    while (*cursor != '\0') {
        high = hex_value((unsigned char)cursor[0]);
        low = cursor[1] == '\0' ? -1 : hex_value((unsigned char)cursor[1]);
        if (high < 0 || low < 0 || byte_count >= KAV_SIGNATURE_SIZE) {
            return -1;
        }
        signature->bytes[byte_count++] =
            (unsigned char)((high << 4) | low);
        cursor += 2;
    }
    if (byte_count == 0) {
        return -1;
    }

    memcpy(signature->name, line, name_length);
    signature->name[name_length] = '\0';
    signature->length = byte_count;
    return 1;
}

void kav_build_prefix(const KavSignature *signature,
                      unsigned int prefix[KAV_SIGNATURE_SIZE])
{
    unsigned int index;
    unsigned int matched;

    if (signature == NULL || prefix == NULL || signature->length == 0) {
        return;
    }
    prefix[0] = 0;
    matched = 0;
    for (index = 1; index < signature->length; ++index) {
        while (matched > 0 &&
               signature->bytes[index] != signature->bytes[matched]) {
            matched = prefix[matched - 1];
        }
        if (signature->bytes[index] == signature->bytes[matched]) {
            ++matched;
        }
        prefix[index] = matched;
    }
}

int kav_match_chunk(const KavSignature *signature,
                    const unsigned int prefix[KAV_SIGNATURE_SIZE],
                    unsigned int *matched,
                    const unsigned char *buffer,
                    unsigned int count)
{
    unsigned int index;

    if (signature == NULL || prefix == NULL || matched == NULL ||
        (buffer == NULL && count != 0) ||
        signature->length == 0 || *matched >= signature->length) {
        return 0;
    }
    for (index = 0; index < count; ++index) {
        while (*matched > 0 &&
               buffer[index] != signature->bytes[*matched]) {
            *matched = prefix[*matched - 1];
        }
        if (buffer[index] == signature->bytes[*matched]) {
            ++(*matched);
        }
        if (*matched == signature->length) {
            return 1;
        }
    }
    return 0;
}
