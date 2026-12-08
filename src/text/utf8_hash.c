/** @file utf8_hash.c
 * @brief ASCII case-folding, substring search, whitespace trimming,
 *        and strict RFC 3629 UTF-8 validation and codepoint iteration.
 */
#include "cels/text/format.h"

static char _CelAsciiLower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static bool _CelIsAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

bool _CelStrEqualsIgnoreCase(CelStr a, CelStr b) {
    if (a.length != b.length) {
        return false;
    }
    if (a.length == 0u) {
        return true;
    }
    if (a.data == NULL || b.data == NULL) {
        return false;
    }
    for (size_t i = 0u; i < a.length; ++i) {
        if (_CelAsciiLower(a.data[i]) != _CelAsciiLower(b.data[i])) {
            return false;
        }
    }
    return true;
}

bool _CelStrContains(CelStr str, CelStr needle) {
    if (needle.length == 0u) {
        return true;
    }
    if (str.data == NULL || needle.data == NULL || needle.length > str.length) {
        return false;
    }
    const size_t limit = str.length - needle.length;
    const char   first = needle.data[0];
    for (size_t i = 0u; i <= limit; ++i) {
        if (str.data[i] == first &&
            memcmp(str.data + i, needle.data, needle.length) == 0) {
            return true;
        }
    }
    return false;
}

CelStr _CelStrTrim(CelStr str) {
    if (str.data == NULL || str.length == 0u) {
        return CEL_LITERAL(CelStr, str.data, 0u);
    }
    size_t start = 0u;
    size_t end   = str.length;
    while (start < end && _CelIsAsciiSpace(str.data[start])) {
        ++start;
    }
    while (end > start && _CelIsAsciiSpace(str.data[end - 1u])) {
        --end;
    }
    return CEL_LITERAL(CelStr, str.data + start, end - start);
}

static bool _CelIsUtf8Cont(uint8_t b) {
    return (b & 0xC0u) == 0x80u;
}

bool _CelUtf8Next(CelStr s, size_t *ioOffset, uint32_t *outCodepoint) {
    if (outCodepoint != NULL) {
        *outCodepoint = 0u;
    }
    if (ioOffset == NULL) {
        return false;
    }
    const size_t pos = *ioOffset;
    if (pos >= s.length) {
        return false;
    }
    if (s.data == NULL) {
        return false;
    }

    const uint8_t *const bytes = (const uint8_t *)s.data;
    const size_t         rem   = s.length - pos;
    const uint8_t        b0    = bytes[pos];

    /* 1-byte ASCII: U+0000 .. U+007F */
    if (b0 <= 0x7Fu) {
        if (outCodepoint != NULL) {
            *outCodepoint = (uint32_t)b0;
        }
        *ioOffset = pos + 1u;
        return true;
    }

    /* 2-byte sequence: U+0080 .. U+07FF (0xC0, 0xC1 are overlong and rejected) */
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (rem < 2u) {
            return false;
        }
        const uint8_t b1 = bytes[pos + 1u];
        if (!_CelIsUtf8Cont(b1)) {
            return false;
        }
        if (outCodepoint != NULL) {
            *outCodepoint = (((uint32_t)(b0 & 0x1Fu)) << 6u) | (uint32_t)(b1 & 0x3Fu);
        }
        *ioOffset = pos + 2u;
        return true;
    }

    /* 3-byte sequence: U+0800 .. U+FFFF (excluding surrogates U+D800 .. U+DFFF) */
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (rem < 3u) {
            return false;
        }
        const uint8_t b1 = bytes[pos + 1u];
        const uint8_t b2 = bytes[pos + 2u];
        if (!_CelIsUtf8Cont(b1) || !_CelIsUtf8Cont(b2)) {
            return false;
        }
        if (b0 == 0xE0u && b1 < 0xA0u) {
            return false; /* Overlong 3-byte */
        }
        if (b0 == 0xEDu && b1 >= 0xA0u) {
            return false; /* UTF-16 surrogate U+D800 .. U+DFFF */
        }
        if (outCodepoint != NULL) {
            *outCodepoint = (((uint32_t)(b0 & 0x0Fu)) << 12u) |
                            (((uint32_t)(b1 & 0x3Fu)) << 6u)  |
                            (uint32_t)(b2 & 0x3Fu);
        }
        *ioOffset = pos + 3u;
        return true;
    }

    /* 4-byte sequence: U+10000 .. U+10FFFF */
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (rem < 4u) {
            return false;
        }
        const uint8_t b1 = bytes[pos + 1u];
        const uint8_t b2 = bytes[pos + 2u];
        const uint8_t b3 = bytes[pos + 3u];
        if (!_CelIsUtf8Cont(b1) || !_CelIsUtf8Cont(b2) || !_CelIsUtf8Cont(b3)) {
            return false;
        }
        if (b0 == 0xF0u && b1 < 0x90u) {
            return false; /* Overlong 4-byte */
        }
        if (b0 == 0xF4u && b1 >= 0x90u) {
            return false; /* Exceeds U+10FFFF */
        }
        if (outCodepoint != NULL) {
            *outCodepoint = (((uint32_t)(b0 & 0x07u)) << 18u) |
                            (((uint32_t)(b1 & 0x3Fu)) << 12u) |
                            (((uint32_t)(b2 & 0x3Fu)) << 6u)  |
                            (uint32_t)(b3 & 0x3Fu);
        }
        *ioOffset = pos + 4u;
        return true;
    }

    return false;
}

bool _CelUtf8Valid(CelStr s) {
    if (s.length == 0u) {
        return true;
    }
    if (s.data == NULL) {
        return false;
    }
    size_t offset = 0u;
    while (offset < s.length) {
        if (!_CelUtf8Next(s, &offset, NULL)) {
            return false;
        }
    }
    return offset == s.length;
}

size_t _CelUtf8Count(CelStr s) {
    if (s.length == 0u) {
        return 0u;
    }
    if (s.data == NULL) {
        return 0u;
    }
    size_t offset = 0u;
    size_t count  = 0u;
    while (offset < s.length) {
        if (!_CelUtf8Next(s, &offset, NULL)) {
            return 0u;
        }
        ++count;
    }
    return count;
}
