/* The wave's x86 vector code on Apple silicon, through sse2neon (Homebrew). */
#ifndef ZRN_MAC_IMMINTRIN_H
#define ZRN_MAC_IMMINTRIN_H
#include <sse2neon.h>
/* ParticleLoop.cpp asks whether the CPU has fused multiply-add: every ARM one has. */
#define __builtin_cpu_supports(feature) true
#define _mm_fmadd_ps(a, b, c) vfmaq_f32((c), (a), (b))
#endif
