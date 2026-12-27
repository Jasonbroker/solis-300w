/* Runs before .data/.bss. No writable flash or configurable destinations. */
#include "unified.h"
#include "integrity.inc"
#define AT(a) (*(volatile uint32_t *)(a))
_Static_assert(U_BASE==0x08002000u && U_STAGE==U_BASE+0x211u,"single reset ABI");
static _Noreturn __attribute__((noinline)) void stop_integrity(void){
    for(;;)__asm volatile("wfi");
}

void u02_early(uint32_t lr,uint32_t sp,uint32_t vtor){
    /* Latch PH0 before any time-consuming check, with data set before mode. */
    AT(0x40023830u)|=128u;
    (void)AT(0x40023830u);
    __asm volatile("dsb" ::: "memory");
    AT(0x40021c18u)=1;
    AT(0x40021c04u)&=~1u;
    AT(0x40021c08u)=(AT(0x40021c08u)&~3u)|1u;
    AT(0x40021c0cu)&=~3u;
    AT(0x40021c00u)=(AT(0x40021c00u)&~3u)|1u;
    __asm volatile("dsb" ::: "memory");
    volatile uint32_t *note=(volatile uint32_t *)U_NOTE;
    const uint32_t *check=(const uint32_t *)0x08010000u;
    note[0]=0;
    /* SHA-256 over text and constants. Sector 16 contains only two digests.
     * S17 and the whole former secondary area are deliberately never read. */
    if(sp!=0x2001d6e0u || lr!=0x080003b1u || AT(U_BASE)!=0x2005fff8u ||
       AT(U_BASE+4u)!=U_STAGE || AT(0xe000ed08u)!=U_BASE ||
       !guard_digest((const uint32_t *)U_BASE,0xe000u,check) ||
       !guard_digest((const uint32_t *)0x08012000u,0xe000u,check+8))
        stop_integrity();
    note[1]=lr;
    note[2]=sp;
    note[3]=U_STAGE;
    note[4]=vtor;
    note[5]=AT(0x40023874u);
    note[6]=AT(0x40021c14u)&1u;
    note[7]=AT(0x08000004u);
    note[8]=AT(0x08001c34u);
    note[9]=AT(U_BASE);
    note[10]=AT(U_BASE+4u);
    note[11]=1;
    note[12]=check[0];
    note[13]=U_TAG;
    note[14]=AT(0xe000ed08u);
    __asm volatile("dsb" ::: "memory");
    note[0]=U_MARK;
}
