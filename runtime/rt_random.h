/* rt_random.h - random bytes from the system, for everything the game asks for that must be random: /dev/urandom, getrandom, getentropy,
 * arc4random. The last three took rand(), which gives the same numbers after every start (on Windows in every new thread too), so keys and
 * session numbers of the game were the same on every PC. */
#ifndef RT_RANDOM_H
#define RT_RANDOM_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef _WIN32
#include <bcrypt.h>
static inline void rt_random_bytes(uint8_t *b, size_t n) {
    while (n) { ULONG k = n > 0x40000000u ? 0x40000000u : (ULONG)n;
        if (BCryptGenRandom(NULL, b, k, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) { for (ULONG i = 0; i < k; i++) b[i] = (uint8_t)rand(); }
        b += k; n -= k; }
}
#else
static inline void rt_random_bytes(uint8_t *b, size_t n) {
    FILE *f = fopen("/dev/urandom", "rb"); size_t got = f ? fread(b, 1, n, f) : 0; if (f) fclose(f);
    for (size_t i = got; i < n; i++) b[i] = (uint8_t)rand();
}
#endif
#endif
