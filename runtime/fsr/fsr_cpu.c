/* fsr_cpu.c - CPU side of AMD FidelityFX FSR 1 (MIT, see LICENSE-FidelityFX-FSR.txt): the EASU / RCAS constants. */
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>   /* abs / labs (ffx_a.h); Windows headers brought it in implicitly */
#define A_CPU 1
#include "ffx_a.h"
#include "ffx_fsr1.h"
void rt_fsr_easu_consts(uint32_t c[16], uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h) {
    FsrEasuCon(c, c + 4, c + 8, c + 12, (AF1)in_w, (AF1)in_h, (AF1)in_w, (AF1)in_h, (AF1)out_w, (AF1)out_h);
}
void rt_fsr_rcas_consts(uint32_t c[4], float sharpness_stops) { FsrRcasCon(c, sharpness_stops); }
