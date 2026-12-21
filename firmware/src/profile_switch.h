// Included in tasks.c only, before the FreeRTOS default trace macros.
void bus_switch(void *task);
#define traceTASK_SWITCHED_IN() bus_switch(pxCurrentTCB)
