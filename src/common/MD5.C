#include <string.h>
#include "kav.h"

#define ROTATE_LEFT(value, amount) \
    (((value) << (amount)) | ((value) >> (32 - (amount))))

static void encode(unsigned char *output, const unsigned long *input,
                   unsigned int length)
{
    unsigned int index;
    unsigned int out_index;

    out_index = 0;
    for (index = 0; out_index < length; ++index) {
        output[out_index++] = (unsigned char)(input[index] & 0xffUL);
        if (out_index < length) {
            output[out_index++] =
                (unsigned char)((input[index] >> 8) & 0xffUL);
        }
        if (out_index < length) {
            output[out_index++] =
                (unsigned char)((input[index] >> 16) & 0xffUL);
        }
        if (out_index < length) {
            output[out_index++] =
                (unsigned char)((input[index] >> 24) & 0xffUL);
        }
    }
}

static void decode(unsigned long *output, const unsigned char *input,
                   unsigned int length)
{
    unsigned int index;
    unsigned int out_index;

    out_index = 0;
    for (index = 0; out_index < length; ++index) {
        output[index] = (unsigned long)input[out_index++];
        output[index] |= (unsigned long)input[out_index++] << 8;
        output[index] |= (unsigned long)input[out_index++] << 16;
        output[index] |= (unsigned long)input[out_index++] << 24;
    }
}

static void transform(unsigned long state[4], const unsigned char block[64])
{
    static const unsigned long constants[64] = {
        0xd76aa478UL, 0xe8c7b756UL, 0x242070dbUL, 0xc1bdceeeUL,
        0xf57c0fafUL, 0x4787c62aUL, 0xa8304613UL, 0xfd469501UL,
        0x698098d8UL, 0x8b44f7afUL, 0xffff5bb1UL, 0x895cd7beUL,
        0x6b901122UL, 0xfd987193UL, 0xa679438eUL, 0x49b40821UL,
        0xf61e2562UL, 0xc040b340UL, 0x265e5a51UL, 0xe9b6c7aaUL,
        0xd62f105dUL, 0x02441453UL, 0xd8a1e681UL, 0xe7d3fbc8UL,
        0x21e1cde6UL, 0xc33707d6UL, 0xf4d50d87UL, 0x455a14edUL,
        0xa9e3e905UL, 0xfcefa3f8UL, 0x676f02d9UL, 0x8d2a4c8aUL,
        0xfffa3942UL, 0x8771f681UL, 0x6d9d6122UL, 0xfde5380cUL,
        0xa4beea44UL, 0x4bdecfa9UL, 0xf6bb4b60UL, 0xbebfbc70UL,
        0x289b7ec6UL, 0xeaa127faUL, 0xd4ef3085UL, 0x04881d05UL,
        0xd9d4d039UL, 0xe6db99e5UL, 0x1fa27cf8UL, 0xc4ac5665UL,
        0xf4292244UL, 0x432aff97UL, 0xab9423a7UL, 0xfc93a039UL,
        0x655b59c3UL, 0x8f0ccc92UL, 0xffeff47dUL, 0x85845dd1UL,
        0x6fa87e4fUL, 0xfe2ce6e0UL, 0xa3014314UL, 0x4e0811a1UL,
        0xf7537e82UL, 0xbd3af235UL, 0x2ad7d2bbUL, 0xeb86d391UL
    };
    static const unsigned int shifts[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
    };
    unsigned long words[16];
    unsigned long a;
    unsigned long b;
    unsigned long c;
    unsigned long d;
    unsigned int i;

    decode(words, block, 64);
    a = state[0];
    b = state[1];
    c = state[2];
    d = state[3];
    for (i = 0; i < 64; ++i) {
        unsigned long function;
        unsigned int word_index;
        unsigned long temporary;

        if (i < 16) {
            function = (b & c) | ((~b) & d);
            word_index = i;
        } else if (i < 32) {
            function = (d & b) | ((~d) & c);
            word_index = (5U * i + 1U) % 16U;
        } else if (i < 48) {
            function = b ^ c ^ d;
            word_index = (3U * i + 5U) % 16U;
        } else {
            function = c ^ (b | (~d));
            word_index = (7U * i) % 16U;
        }
        temporary = d;
        d = c;
        c = b;
        b = b + ROTATE_LEFT(a + function + constants[i] +
                            words[word_index], shifts[i]);
        a = temporary;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void __cdecl kav_md5_init(KavMd5Context *context)
{
    context->count[0] = 0;
    context->count[1] = 0;
    context->state[0] = 0x67452301UL;
    context->state[1] = 0xefcdab89UL;
    context->state[2] = 0x98badcfeUL;
    context->state[3] = 0x10325476UL;
}

void __cdecl kav_md5_update(KavMd5Context *context, const unsigned char *data,
                    unsigned int length)
{
    unsigned int index;
    unsigned int part_length;
    unsigned int i;

    index = (unsigned int)((context->count[0] >> 3) & 0x3fUL);
    context->count[0] += (unsigned long)length << 3;
    if (context->count[0] < ((unsigned long)length << 3)) {
        ++context->count[1];
    }
    context->count[1] += (unsigned long)length >> 29;
    part_length = 64U - index;
    if (length >= part_length) {
        memcpy(context->buffer + index, data, part_length);
        transform(context->state, context->buffer);
        for (i = part_length; i + 63U < length; i += 64U) {
            transform(context->state, data + i);
        }
        index = 0;
    } else {
        i = 0;
    }
    memcpy(context->buffer + index, data + i, length - i);
}

void __cdecl kav_md5_final(unsigned char digest[16], KavMd5Context *context)
{
    static const unsigned char padding[64] = { 0x80 };
    unsigned char bits[8];
    unsigned int index;
    unsigned int padding_length;

    encode(bits, context->count, 8);
    index = (unsigned int)((context->count[0] >> 3) & 0x3fUL);
    padding_length = (index < 56U) ? (56U - index) : (120U - index);
    kav_md5_update(context, padding, padding_length);
    kav_md5_update(context, bits, 8);
    encode(digest, context->state, 16);
    memset(context, 0, sizeof(*context));
}

