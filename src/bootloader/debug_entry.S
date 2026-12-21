// ELF entry point of the UI and core images (PICO_USE_BOOTLOADER builds).
//
// A debugger (gdb "load", CLion Debug) starts an ELF at its entry point. The SDK's own entry point
// restarts through the boot ROM, so our bootloader would boot the last game instead of the image
// that was just loaded. This entry tells the bootloader which image to boot (watchdog scratch 0/1,
// kept without a reset), then restarts through the boot ROM the same way, so the image boots exactly
// as it does from the bootloader (flash set up, clocks, VTOR).

#include "hardware/regs/addressmap.h"
#include "hardware/regs/watchdog.h"

.syntax unified
.cpu cortex-m0plus
.thumb

.section .text.retropico_debug_entry, "ax"
.global retropico_debug_entry
.type retropico_debug_entry, %function
.thumb_func
retropico_debug_entry:
    ldr r0, =(WATCHDOG_BASE + WATCHDOG_SCRATCH0_OFFSET)
    ldr r1, =0xc5ae52ab                 // FLASH_MAGIC_DEBUG (bootloader.h)
    ldr r2, =__logical_binary_start     // this image's vector table
    str r2, [r0, #4]                    // scratch 1
    str r1, [r0]                        // scratch 0
    movs r0, #0                         // boot ROM vector table
    ldr r1, =(PPB_BASE + 0xed08)        // VTOR
    str r0, [r1]
    ldmia r0!, {r1, r2}
    msr msp, r1
    bx r2
