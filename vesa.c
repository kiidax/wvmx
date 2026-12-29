#include <u.h>
#include <libc.h>
#include "dat.h"
#include "fns.h"

void
vesainit(void)
{
}

u32int
vesaio(int isin, u16int port, u32int val, int sz, void *)
{
	if(sz != 2) return iowhine(isin, port, val, sz, nil);
	return 0;
}
