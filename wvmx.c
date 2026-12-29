#include <u.h>
#include <libc.h>
#include <thread.h>
#include "dat.h"
#include "fns.h"

char *segname;
int segrclose;
Region *mmap;
int ctlfd, regsfd, mapfd, waitfd;
Channel *waitch, *sleepch, *notifch;
enum { MSEC = 1000*1000, MinSleep = MSEC, SleeperPoll = 2000*MSEC } ;
int getexit, state, debug;
typedef struct VmxNotif VmxNotif;
struct VmxNotif {
	void (*f)(void *);
	void *arg;
};

int ctl(char *fmt, ...) {
	printf(fmt);
	return 0;
}

void
modregion(Region *r)
{
	static int slot = 0;
	extern int setmemregion(int slot, uvlong start, uvlong end, void *addr);

	if(setmemregion(slot++, r->start, r->end, r->v) < 0)
		vmerror("updating memory map: %r");

	fprintf(stderr, "modregion: ");
	if(r->segname == nil){
		if(fprintf(stderr, "--- wb %#llx %#llx\n", (uvlong)r->start, (uvlong)r->end) < 0)
			vmerror("updating memory map: %r");
	}else
		if(fprintf(stderr, "%c%c%c wb %#llx %#llx %s %#llx\n",
			(r->type & REGR) != 0 ? 'r' : '-',
			(r->type & REGW) != 0 ? 'w' : '-',
			(r->type & REGX) != 0 ? 'x' : '-',
			(uvlong)r->start, (uvlong)r->end, r->segname, (uvlong)r->segoff) < 0)
			vmerror("updating memory map: %r");
}

void *
emalloc(ulong sz)
{
	void *p = malloc(sz);
	memset(p, 0, sz);
	return p;
}

void
vmerror(char *fmt, ...)
{
	va_list arg;

	va_start(arg, fmt);
	vfprintf(stderr, fmt, arg);
	va_end(arg);
	fprintf(stderr, "\n");
	fflush(stderr);
}

Region *
mkregion(u64int pa, u64int end, int type)
{
	Region *r, *s, **rp;

	r = emalloc(sizeof(Region));
	if(end < pa) sysfatal("end of region %p before start of region %#p", (void*)end, (void*)pa);
	if((pa & BY2PG-1) != 0 || (end & BY2PG-1) != 0) sysfatal("address %#p not page aligned", (void*)pa);
	r->start = pa;
	r->end = end;
	r->type = type;
	for(s = mmap; s != nil; s = s->next)
		if(!(end < s->start && end < s->end || pa >= s->start && pa >= s->end))
			sysfatal("region %#p-%#p overlaps region %#p-%#p", (void*)pa, (void*)end, (void*)s->start, (void*)s->end);
	for(rp = &mmap; (*rp) != nil && (*rp)->start < end; rp = &(*rp)->next)
		;
	r->next = *rp;
	*rp = r;
	return r;
}

Region *
regptr(u64int addr)
{
	Region *r;

	for(r = mmap; r != nil; r = r->next)
		if(addr >= r->start && addr < r->end)
			return r;
	return nil;
}

void *
gptr(u64int addr, u64int len)
{
	Region *r;

	if(addr + len < addr)
		return nil;
	for(r = mmap; r != nil; r = r->next)
		if(addr >= r->start && addr < r->end){
			if(addr + len > r->end)
				return nil;
			return (uchar *) r->v + (addr - r->start);
		}
	return nil;
}

uintptr
gpa(void *v)
{
	Region *r;

	for(r = mmap; r != nil; r = r->next)
		if(v >= r->v && v < r->ve)
			return (uchar *) v - (uchar *) r->v + r->start;
	return -1;
}

uintptr
gavail(void *v)
{
	Region *r;

	for(r = mmap; r != nil; r = r->next)
		if(v >= r->v && v < r->ve)
			return (uchar *) r->ve - (uchar *) v;
	return 0;
}

void *
gend(void *v)
{
	return (u8int *) v + gavail(v);
}

static void
mksegment(char *sn)
{
	extern void *vmmalloc(uvlong sz);
	uintptr sz;
	Region *r;
	u8int *gmem, *p;

	sz = BY2PG; /* temporary page */
	sz += 256*1024; /* vga */
	for(r = mmap; r != nil; r = r->next){
		if((r->type & REGALLOC) == 0)
			continue;
		r->segname = sn;
		if(sz + (r->end - r->start) < sz)
			sysfatal("out of address space");
		sz += r->end - r->start;
	}
	gmem = vmmalloc(sz);
	if(gmem == nil)
		sysfatal("cannot allocate memory for VM.");
	p = gmem;
	for(r = mmap; r != nil; r = r->next){
		if(r->segname == nil) continue;
		r->segoff = p - gmem;
		r->v = p;
		p += r->end - r->start;
		r->ve = p;
	}
	/* vga */
	r = regptr(0xa0000);
	r->segoff = p - gmem;
	r->v = p;
	p += 256*1024;
	r->ve = p;

	for(r = mmap; r != nil; r = r->next)
		modregion(r);

#if 0
	*(((u8int *)gmem) + 0x400) = 0x3f8 & 255;
	*(((u8int *)gmem) + 0x401) = 0x3f8 >> 8;
	*(((u8int *)gmem) + 0x402) = 0x2f8 & 255;
	*(((u8int *)gmem) + 0x403) = 0x2f8 >> 8;

	*(((u8int *)gmem) + 0x413) = 640 & 255;
	*(((u8int *)gmem) + 0x414) = 640 >> 8;
#endif
}

static int mainid;

void
sendnotif(void (*f)(void *), void *arg)
{
	VmxNotif notif = {f, arg};
	if(threadid() == mainid)
		f(arg);
	else
		send(notifch, &notif);
}

uvlong
rget(char *reg)
{return 0;}

static void
sleepwakeup(void)
{
	// printf("wakeup\n");
	pitadvance();
	rtcadvance();
	// ctl_irq(0x24);
}

static void
sleeperproc(void *)
{
	extern int waittimer(void (*fn)(void), int, int);
	threadsetname("sleeper");
	waittimer(sleepwakeup, MinSleep, SleeperPoll);
}

extern void vgainit(int);
extern void pciinit(void);
extern void pcibusmap(void);
extern void cpuidinit(void);
extern void vgafbparse(char *);
extern void init9p(char *);

static void
runloop(void)
{
	char *waitmsg;
	ulong ul;
	VmxNotif notif;

	// proccreate(waitproc, nil, 4096);
	proccreate(sleeperproc, nil, 4096);
	// launch();

	for(;;){
		// printf("notifch: wait\n");
		recv(notifch, &notif);
		// printf("notifch: wake\n");
		notif.f(notif.arg);
	}

}

int cmdlinen;
char **cmdlinev;
int bootmodn;
char **bootmod;

void
rpoke(char *reg, uvlong val, int clean)
{

}

u32int entry_addr;
u32int bi_addr;

void vmxsetup();

static void
usage(void)
{
	fprintf(stderr, "usage: wvmx [ -M mem ] [ -c com1rd[,com1wr] ] [ -C com2rd[,com2r] ] [ -n nic ]\n");
	fprintf(stderr, "            [ -d blockfile ] [ -m module ] [ -v|-w vga ] [ -9 srv ] kernel [ args ... ]\n");
	exit(1);
}

void
threadmain(int argc, char *argv[])
{
	static int (*edev[16])(char *);
	static char *edevt[nelem(edev)];
	static char *edevaux[nelem(edev)];
	static int edevn;
	static uvlong gmemsz = 64*1024*1024;

	ARGBEGIN{
	case 'c':
		uartinit(0, EARGF(usage()));
		break;
	case 'C':
		uartinit(1, EARGF(usage()));
		break;
	case 'd':
		assert(edevn < nelem(edev));
		edevaux[edevn] = strdup(EARGF(usage()));
		if(strncmp(edevaux[edevn], "ide:", 4) == 0){
			edevaux[edevn] += 4;
			edev[edevn] = mkideblk;
			edevt[edevn] = "ide block";
		}else{
			edev[edevn] = mkvioblk;
			edevt[edevn] = "virtio block";
		}
		edevn++;
		break;
	case 'D':
		debug++;
		break;
	case 'M':
		gmemsz = strtoul(EARGF(usage()), NULL, 10);
		if(gmemsz != (uintptr) gmemsz) sysfatal("too much memory for address space");
		break;
	default:
		usage();
	}ARGEND

	cmdlinen = argc - 1;
	cmdlinev = argv + 1;

	extern uintptr fbsz, fbaddr;
	int i;
	int newwin = 0;

	if(gmemsz < 1<<20) sysfatal("640 KB of RAM is not enough for everyone");
	mkregion(0, 0xa0000, REGALLOC|REGFREE|REGRWX);
	mkregion(0xa0000, 0xc0000, REGALLOC|REGRWX);
	mkregion(0xc0000, 0x100000, REGALLOC|REGRES|REGRWX);
	if(fbsz != 0 && fbaddr < gmemsz){
		mkregion(0x100000, fbaddr, REGALLOC|REGFREE|REGRWX);
		mkregion(fbaddr + fbsz, gmemsz, REGALLOC|REGFREE|REGRWX);
	}else
		mkregion(0x100000, gmemsz, REGALLOC|REGFREE|REGRWX);
	if(fbsz != 0){
		if(fbaddr < 1<<20) sysfatal("framebuffer must not be within first 1 MB");
		if(fbaddr != (u32int) fbaddr || (u32int)(fbaddr+fbsz) < fbaddr) sysfatal("framebuffer must be within first 4 GB");
		mkregion(fbaddr, fbaddr+fbsz, REGALLOC|REGRWX);
	}

	vmxsetup();
	mksegment(segname);
	loadkernel(argv[0]);

	extern int cpu_init(u32int entry_addr, u32int bi_addr);
	if (cpu_init(entry_addr, bi_addr) != 0) {
		fprintf(stderr, "failed to initialize CPUs\n");
		exit(1);
	}

	// dump_kvm_regs(vcpufd);
	extern void cpu_start(void);
	cpu_start();

	mainid = threadid();
	waitch = chancreate(sizeof(char *), 32);
	sleepch = chancreate(sizeof(ulong), 32);
	notifch = chancreate(sizeof(VmxNotif), 16);
	pciinit();

	vgainit(newwin);

	for(i = 0; i < edevn; i++)
		if(edev[i](edevaux[i]) < 0)
			sysfatal("%s: %r", edevt[i]);

	pcibusmap();

	runloop();
}
