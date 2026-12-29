#include <u.h>
#include <libc.h>
#include "dat.h"
#include "fns.h"

int
mkideblk(char *fn)
{
	return -1;
}

u32int
ideio(int isin, u16int port, u32int val, int sz, void *)
{
	return iowhine(isin, port, val, sz, nil);
}
