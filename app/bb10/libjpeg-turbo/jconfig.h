/* libjpeg-turbo as the player has it: what its configure would have found on BlackBerry 10 (README.megler). */
#define JPEG_LIB_VERSION 80
#define LIBJPEG_TURBO_VERSION 1.5.3
#define LIBJPEG_TURBO_VERSION_NUMBER 1005003
#define BITS_IN_JSAMPLE 8
#define C_ARITH_CODING_SUPPORTED 1
#define D_ARITH_CODING_SUPPORTED 1
/* (NEON on 32-bit ARM; without it jsimd_none.c is compiled for simd/: tools/test-pictures.py on a PC's own processor.) */
#if defined(__arm__) && (defined(__ARM_NEON__) || defined(__ARM_NEON))
#define WITH_SIMD 1
#endif
#define HAVE_LOCALE_H 1
#define HAVE_STDDEF_H 1
#define HAVE_STDLIB_H 1
#define HAVE_UNSIGNED_CHAR 1
#define HAVE_UNSIGNED_SHORT 1
#define MEM_SRCDST_SUPPORTED 1
#define NEED_SYS_TYPES_H 1
