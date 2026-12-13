#include "shader_checksum.h"

#include <math.h>
#include <string.h>

// The checksum is the well-known MD5, except for the way the last block is filled.

// Mixes 16 numbers into the checksum.
static void add_block(UINT32 checksum[4], const UINT32 block[16])
{
    static const int ROTATIONS[4][4] = { { 7, 12, 17, 22 }, { 5, 9, 14, 20 }, { 4, 11, 16, 23 }, { 6, 10, 15, 21 } };

    UINT32 a = checksum[0], b = checksum[1], c = checksum[2], d = checksum[3];
    for (int i = 0; i < 64; ++i)
    {
        UINT32 mixed;
        int position;
        if (i < 16)      { mixed = (b & c) | (~b & d); position = i; }
        else if (i < 32) { mixed = (d & b) | (~d & c); position = (5 * i + 1) % 16; }
        else if (i < 48) { mixed = b ^ c ^ d;          position = (3 * i + 5) % 16; }
        else             { mixed = c ^ (b | ~d);       position = (7 * i) % 16; }

        const UINT32 constant = (UINT32)(INT64)floor(fabs(sin(i + 1.0)) * 4294967296.0);
        const UINT32 sum = a + mixed + constant + block[position];
        const int rotation = ROTATIONS[i / 16][i % 4];
        a = d;
        d = c;
        c = b;
        b += (sum << rotation) | (sum >> (32 - rotation));
    }
    checksum[0] += a;
    checksum[1] += b;
    checksum[2] += c;
    checksum[3] += d;
}

void shader_update_checksum(UINT32* shader)
{
    // The first 20 bytes are the name "DXBC" and the checksum itself. They don't count.
    const BYTE* data = (const BYTE*)shader + 20;
    const UINT32 size = shader[6] - 20;

    UINT32 checksum[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    UINT32 done = 0;
    UINT32 block[16];
    for (; size - done >= 64; done += 64)
    {
        memcpy(block, data + done, 64);
        add_block(checksum, block);
    }

    // What is left over, then a single 1 (0x80), then zeros, and the size in two places.
    const UINT32 left = size - done;
    const UINT32 size_in_bits = size * 8;
    const UINT32 last_number = size * 2 | 1;
    memset(block, 0, sizeof(block));
    if (left >= 56)  // doesn't fit into one block together with the sizes
    {
        memcpy(block, data + done, left);
        ((BYTE*)block)[left] = 0x80;
        add_block(checksum, block);
        memset(block, 0, sizeof(block));
    }
    else
    {
        memcpy(block + 1, data + done, left);
        ((BYTE*)(block + 1))[left] = 0x80;
    }
    block[0] = size_in_bits;
    block[15] = last_number;
    add_block(checksum, block);

    memcpy(shader + 1, checksum, sizeof(checksum));
}
