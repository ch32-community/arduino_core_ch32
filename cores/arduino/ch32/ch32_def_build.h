#ifndef _CH32_DEF_BUILD_
#define _CH32_DEF_BUILD_

/* Selects the startup file and the device class macro (CH32V20x_D6/D8/D8W,
   CH32V30x_D8/D8C): a class macro from the build wins, otherwise the chip
   define (build.chip) selects it. Included by the startup file and by
   ch32_def.h, so C code is built for the same class. */

#if !defined(COM_STARTUP_FILE)

  #if defined(CH32V00x)
     #define  COM_STARTUP_FILE "startup_ch32v00x.S"
  #elif defined(CH32VM00X)
     #define  COM_STARTUP_FILE "startup_ch32v00X.S"
  #elif defined(CH32X035)
     #define  COM_STARTUP_FILE "startup_ch32x035.S"

  #elif defined(CH32V10x_3V3)
     #define  COM_STARTUP_FILE "startup_ch32v10x_3v3.S"
  #elif defined(CH32V10x_5V)
     #define  COM_STARTUP_FILE "startup_ch32v10x_5v.S"
     
  /* V20x/V30x: a class macro given to the build wins over the chip. WCH's
     ch32v20x.h and ch32v30x.h also only pick a class when none is defined,
     so the startup file and C code use the same class */
  #elif defined(CH32V20x_D8W)
      #define COM_STARTUP_FILE "startup_ch32v20x_D8W.S"
  #elif defined(CH32V20x_D8)
      #define COM_STARTUP_FILE "startup_ch32v20x_D8.S"
  #elif defined(CH32V20x_D6)
      #define COM_STARTUP_FILE "startup_ch32v20x_D6.S"
  #elif defined(CH32V30x_D8C)
      #define COM_STARTUP_FILE "startup_ch32v30x_D8C.S"
  #elif defined(CH32V30x_D8)
      #define COM_STARTUP_FILE "startup_ch32v30x_D8.S"

  /* without a class macro, the chip define (build.chip) selects it */
  #elif defined(CH32V208)
      #define COM_STARTUP_FILE "startup_ch32v20x_D8W.S"
      #define CH32V20x_D8W
  #elif defined(CH32V203xB)
      #define COM_STARTUP_FILE "startup_ch32v20x_D8.S"
      #define CH32V20x_D8
  #elif defined(CH32V203)
      #define COM_STARTUP_FILE "startup_ch32v20x_D6.S"
      #define CH32V20x_D6
  #elif defined(CH32V30x_C)
      #define COM_STARTUP_FILE "startup_ch32v30x_D8C.S"
      #define CH32V30x_D8C
  #elif defined(CH32V30x)
      #define COM_STARTUP_FILE "startup_ch32v30x_D8.S"
      #define CH32V30x_D8

  #elif defined(CH32V4x7)
     #define COM_STARTUP_FILE "startup_ch32v4x7.S"

  #elif defined(CH32L10x)  
      #define  COM_STARTUP_FILE  "startup_ch32l103.S"   
  #else
    #error "Unknow chip!"
  #endif
#else
  #warning "No startup file defined !"
#endif /* CHIP Define */
#endif /* _CH32_DEF_BUILD_ */

