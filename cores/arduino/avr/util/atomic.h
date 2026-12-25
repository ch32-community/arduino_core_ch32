/*
 * AVR <util/atomic.h> compatibility for libraries written for AVR
 * (e.g. RadioHead). ATOMIC_BLOCK / NONATOMIC_BLOCK work as on AVR,
 * using the core's noInterrupts()/interrupts() (__disable_irq/__enable_irq).
 * The previous state is the global interrupt enable bit MIE. On QingKe V4
 * (V20x, V30x, X035, L10x, V4x7) main() runs in user mode, where mstatus
 * traps, so MIE is read and switched through gintenr (CSR 0x800), its
 * user-mode mirror.
 */

/*
 * MxRD 261030: Review by coderabbit noted some concerns, that sounded serious
 * enough to warrant implementation:
 *    Preserve MPIE when restoring interrupts in an interrupt handler.
 *        ATOMIC_RESTORESTATE saves only MIE. On CH32V00x, __disable_irq()  also 
 *        clears MPIE (0x80). After mret, MIE becomes zero, so later interrupts
 *        remain disabled. Preserve MPIE during restore and restore only the 
 *        intended MIE state.
 *    Add a compiler barrier before enabling interrupts.
 *    Place the compiler barrier before re-enabling interrupts.
 *        __enable_irq() lacks a memory clobber, so a preceding flag write can 
 *        move after interrupt enable. An ISR can then run before it observes the
 *        flag and observe stale or partially updated state. 
 *        To correct this add a memory-clobber barrier before __enable_irq().
 *    Add a compiler barrier after restoring disabled interrupts.
 *        When NONATOMIC_RESTORESTATE restores a disabled state, __disable_irq() has
 *        no "memory" clobber. The compiler can move a following shared-data update 
 *        before the disable instruction. An ISR can then interrupt that update. 
 *        To correct this add a barrier after the conditional restore.
 */

#ifndef _UTIL_ATOMIC_H_
#define _UTIL_ATOMIC_H_

#include "Arduino.h"

static __inline__ uint32_t __ch32_irq_state(void)
{
  uint32_t state;
#if defined(CH32V00x) || defined(CH32VM00X) || defined(CH32V10x)
  __asm__ volatile ("csrr %0, mstatus" : "=r"(state) :: "memory");
#else
  __asm__ volatile ("csrr %0, 0x800" : "=r"(state) :: "memory");
#endif
  return state & 0x8;   /* MIE */
}

/* Switch only MIE. __disable_irq()/__enable_irq() also write MPIE (0x88),
 * which mret copies back into MIE: inside an interrupt handler, a block that
 * cleared MPIE on entry (or a cleanup that saved MIE = 0) would leave
 * interrupts off after the handler returns. The saved state is MIE only, so
 * MPIE must never be touched, on entry or in cleanup.
 * Series that run main() in machine mode use mstatus. The QingKe V4 series
 * (V20x, V30x, X035, L10x, V4x7) use gintenr, whose bits 3 and 7 map to MIE
 * and MPIE. There, MIE stays set inside a handler except at the deepest
 * nesting level, e.g. a timer interrupt that preempted SysTick (priority
 * 0xFF): a block in that handler is where MPIE used to get lost. The QingKe
 * V4 manual asks for fence.i after masking global interrupts through a CSR. */
static __inline__ void __ch32_mie_off(void)
{
#if defined(CH32V00x) || defined(CH32VM00X) || defined(CH32V10x)
  __asm__ volatile ("csrc mstatus, %0" :: "r"(0x8) : "memory");
#else
  __asm__ volatile ("csrc 0x800, %0\n\tfence.i" :: "r"(0x8) : "memory");
#endif
}

static __inline__ void __ch32_mie_on(void)
{
#if defined(CH32V00x) || defined(CH32VM00X) || defined(CH32V10x)
  __asm__ volatile ("csrs mstatus, %0" :: "r"(0x8) : "memory");
#else
  __asm__ volatile ("csrs 0x800, %0" :: "r"(0x8) : "memory");
#endif
}

static __inline__ uint8_t __ch32_irq_off_ret1(void)
{
  __ch32_mie_off();
  __asm__ volatile ("" ::: "memory");
  return 1;
}

static __inline__ uint8_t __ch32_irq_on_ret1(void)
{
  __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
  __ch32_mie_on();
  __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
  return 1;
}

static __inline__ void __ch32_irq_restore(const uint32_t *state)
{
  if (*state) {
    __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
    __ch32_mie_on();
    __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
  } else {
    __ch32_mie_off();
    __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier after disabling interrupts
  }
}

static __inline__ void __ch32_irq_force_on(const uint32_t *state)
{
  (void)state;
  __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
  __ch32_mie_on();
  __asm__ volatile ("" ::: "memory");  // MxRD: compiler barrier before and after enabling interrupts
}

static __inline__ void __ch32_irq_force_off(const uint32_t *state)
{
  (void)state;
  __ch32_mie_off();
  __asm__ volatile ("" ::: "memory");
}

#define ATOMIC_BLOCK(type)      for (type, __ToDo = __ch32_irq_off_ret1(); __ToDo; __ToDo = 0)
#define NONATOMIC_BLOCK(type)   for (type, __ToDo = __ch32_irq_on_ret1(); __ToDo; __ToDo = 0)

#define ATOMIC_RESTORESTATE     uint32_t __ch32_state __attribute__((__cleanup__(__ch32_irq_restore))) = __ch32_irq_state()
#define ATOMIC_FORCEON          uint32_t __ch32_state __attribute__((__cleanup__(__ch32_irq_force_on))) = 0
#define NONATOMIC_RESTORESTATE  uint32_t __ch32_state __attribute__((__cleanup__(__ch32_irq_restore))) = __ch32_irq_state()
#define NONATOMIC_FORCEOFF      uint32_t __ch32_state __attribute__((__cleanup__(__ch32_irq_force_off))) = 0

#endif /* _UTIL_ATOMIC_H_ */
