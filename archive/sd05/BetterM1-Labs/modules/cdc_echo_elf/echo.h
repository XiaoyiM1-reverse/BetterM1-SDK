#include "m1_cdc.h"

/* Serialized calls; a fault requires a successful stop before reuse. */
void echo_reset(void);
bool echo_poll(void);
