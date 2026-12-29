#include <u.h>
#include <libc.h>
#include "dat.h"
#include "fns.h"

static uchar *fb, *tfb;
uintptr fbsz;
uintptr fbaddr;
int vesamode = 1;

VgaMode *curmode, *nextmode, *modes, **modeslast = &modes;
int curhbytes, nexthbytes;
int vesamode, maxw, maxh;
int novga;

VgaMode textmode = {
	.w = 640, .h = 400, .no = 3
};


u32int
vgaio(int isin, u16int port, u32int val, int sz, void *)
{
	// return iowhine(isin, port, val, sz, nil);
	return 0;
}

void
vgainit(int new)
{
	PCIDev *d;
	extern void vesainit(void);
	if(vesamode){
		d = mkpcidev(allocbdf(), 0x06660666, 0x03000000, 0);
		mkpcibar(d, BARMEM32 | BARPREF, fbaddr, fbsz, nil, nil);
		vesainit();
	}
}
