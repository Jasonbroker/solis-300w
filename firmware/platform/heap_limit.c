#include <stdint.h>
#include <stddef.h>
#include <errno.h>
extern char _end, _estack;
void *_sbrk(ptrdiff_t inc) {
 static uintptr_t cursor;
 const uintptr_t start=(uintptr_t)&_end, limit=(uintptr_t)&_estack-4096;
 if (!cursor) cursor=start;
 uintptr_t old=cursor;
 if(inc>(ptrdiff_t)(limit-old) || inc<-(ptrdiff_t)(old-start)) {
   errno=ENOMEM;
   return (void*)-1;
 }
 cursor+=inc;
 return (void*)old;
}
