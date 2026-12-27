/* Entered at the unique U02 Reset_Handler from S0 via ed90_call.
   * Preserve the reset evidence before the C runtime changes the stack. */
  cpsid i
  mov r0, lr
  mrs r1, msp
  ldr r3, =0xe000ed08
  ldr r2, [r3]
  ldr r4, =g_pfnVectors
  str r4, [r3]
  dsb
  isb
  ldr r4, [r4]
  movs r5, #0
  msr basepri, r5
  msr faultmask, r5
  msr control, r5
  isb
  msr msp, r4
  bl u02_early
  /* Fall through to the SDK's usual init of .data, .bss, and SystemInit. */
