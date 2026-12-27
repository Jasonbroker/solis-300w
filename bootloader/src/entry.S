/* S1 is part of the U02 ELF. Only six sites are reachable from S0.
 * A single branch enters this very ELF's Reset_Handler. No chainloader. */
.syntax unified
.thumb
.cpu cortex-m4
.section .compat,"ax",%progbits
.macro park name
.thumb_func
.global \name
\name:
    b.n .
.endm
.org 0xbe8,0xff
park old_mem_fault
.org 0xbec,0xff
park old_nmi
.org 0xbf0,0xff
park old_usb
.org 0xc00,0xff
park old_systick
.org 0xc34,0xff
.thumb_func
.global ed90_call
ed90_call:
    b.w Reset_Handler
.org 0xcec,0xff
park old_usage_fault
