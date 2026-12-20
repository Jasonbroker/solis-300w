  /* PB1 only. BL2 has left the GPIOA clock on. Drive just PA8, the LCD
     backlight, before using RAM, the stack, SPI, SysTick or any C library.
     Three visible intervals over the retained BL2 screen, then normal CRT. */
  ldr r0, =0x40020000
  mov.w r1, #0x100
  str r1, [r0, #0x18]
  ldr r2, [r0]
  bic.w r2, r2, #0x30000
  orr.w r2, r2, #0x10000
  str r2, [r0]
  movs r3, #3
1:
  str r1, [r0, #0x18]
  mov.w r2, #0x1800000
2:
  subs r2, #1
  bne 2b
  subs r3, #1
  beq 4f
  str r1, [r0, #0x28]
  mov.w r2, #0x1000000
3:
  subs r2, #1
  bne 3b
  b 1b
4:
