#include <u.h>
#include <libc.h>

#undef mmap

#include <assert.h>
#include <fcntl.h>
#include <linux/kvm.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <pthread.h>
#include "dat.h"
#include "fns.h"

#define VCPU_ID 0
#define MULTIBOOT_MAGIC 0x1BADB002

int kvmfd = -1;
int vmfd = -1;
int vcpufd = -1;
struct kvm_run *run = NULL;

int
setmemregion(int slot, uvlong start, uvlong end, void *addr)
{
	int r;
	struct kvm_userspace_memory_region usmem;
	usmem.slot = slot;
	usmem.guest_phys_addr = start;
	usmem.memory_size = end - start;
	usmem.userspace_addr = (uint64_t)addr;
	usmem.flags = 0;
	r = ioctl(vmfd, KVM_SET_USER_MEMORY_REGION, &usmem);
	return r;
}

static void
set_code_segment(struct kvm_segment *s) {
	s->base = 0;
	s->selector = 0x08;
	s->limit = 0xFFFFFFFF;
	s->type = 0x0b;
	s->db = 1;
	s->g = 1;
}

static void
set_data_segment(struct kvm_segment *s) {
	s->base = 0;
	s->selector = 0x10;
	s->limit = 0xFFFFFFFF;
	s->type = 0x03;
	s->db = 1;
	s->g = 1;
}

int
cpu_init(uint32_t entry_addr, uint32_t bi_addr)
{
	int r;
	vcpufd = ioctl(vmfd, KVM_CREATE_VCPU, VCPU_ID);
	assert(vcpufd != -1);

	size_t mmap_size = ioctl(kvmfd, KVM_GET_VCPU_MMAP_SIZE, NULL);
	assert(mmap_size != -1);

	run = mmap(NULL, mmap_size, PROT_READ | PROT_WRITE, MAP_SHARED, vcpufd, 0);
	if (run == MAP_FAILED) {
		close(vcpufd);
		vcpufd = -1;
		return -1;
	}

	struct kvm_cpuid2 *cpuid =
		calloc(1, sizeof(*cpuid) + 100 * sizeof(struct kvm_cpuid_entry2));
	if (cpuid == NULL) {
		munmap(run, mmap_size);
		return -1;
	}
	assert(cpuid != NULL);
	cpuid->nent = 100;
	r = ioctl(kvmfd, KVM_GET_SUPPORTED_CPUID, cpuid);
	assert(r == 0);
	for (uint32_t i = 0; i < cpuid->nent; i++) {
		if (cpuid->entries[i].function == 1) {
			cpuid->entries[i].edx &= ~(1U << 12); // disable MTRR
		}
	}
	r = ioctl(vcpufd, KVM_SET_CPUID2, cpuid);
	assert(r == 0);
	free(cpuid);

	struct kvm_sregs sregs;
	r = ioctl(vcpufd, KVM_GET_SREGS, &sregs);
	assert(r == 0);
	set_code_segment(&sregs.cs);
	set_data_segment(&sregs.ds);
	set_data_segment(&sregs.es);
	set_data_segment(&sregs.fs);
	set_data_segment(&sregs.gs);
	set_data_segment(&sregs.ss);
	sregs.cr0 |= (1 << 0);
	r = ioctl(vcpufd, KVM_SET_SREGS, &sregs);
	assert(r == 0);

	struct kvm_regs regs;
	r = ioctl(vcpufd, KVM_GET_REGS, &regs);
	regs.rax = 0x2BADB002;
	regs.rbx = bi_addr;
	regs.rip = entry_addr;
	regs.rflags = 0x02;
	r = ioctl(vcpufd, KVM_SET_REGS, &regs);
	assert(r == 0);

	return 0;
}

static void dump_kvm_segment(const char *name, const struct kvm_segment *s) {
	printf("%s: base=%016llx limit=%08x selector=%04x type=%01x\n", name, s->base,
		s->limit, s->selector, s->type);
	printf("  present=%01x dpl=%01x db=%01x s=%01x l=%01x g=%01x avl=%01x\n",
		s->present, s->dpl, s->db, s->s, s->l, s->g, s->avl);
}

static void dump_kvm_regs(int vcpufd) {
	int r;

	struct kvm_regs regs;
	r = ioctl(vcpufd, KVM_GET_REGS, &regs);
	// assert(r != -1, "KVM_GET_REGS");
	printf("rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx\n", regs.rax,
		regs.rbx, regs.rcx, regs.rdx);
	printf("rsi=%016llx rdi=%016llx rsp=%016llx rbp=%016llx\n", regs.rsi,
		regs.rdi, regs.rsp, regs.rbp);
	printf("r8 =%016llx r9 =%016llx r10=%016llx r11=%016llx\n", regs.r8, regs.r9,
		regs.r10, regs.r11);
	printf("r12=%016llx r13=%016llx r14=%016llx r15=%016llx\n", regs.r12,
		regs.r13, regs.r14, regs.r15);
	printf("rip=%016llx rflags=%016llx\n", regs.rip, regs.rflags);

	struct kvm_sregs sregs;
	r = ioctl(vcpufd, KVM_GET_SREGS, &sregs);

	dump_kvm_segment("cs", &sregs.cs);
	dump_kvm_segment("ds", &sregs.ds);
	dump_kvm_segment("es", &sregs.es);
	dump_kvm_segment("fs", &sregs.fs);
	dump_kvm_segment("gs", &sregs.gs);
	dump_kvm_segment("ss", &sregs.ss);
	dump_kvm_segment("tr", &sregs.tr);
}

static int trigger_vec = -1;

int
ctl_irq(int n)
{
	extern void unhalt(int);
	trigger_vec = n;
	if (n >= 0) {
		// vmdebug("ctl_irq: %#x", n);
		run->request_interrupt_window = 1;
		unhalt(1);
	}else{
		vmdebug("ctl_irq: cancel");
		run->request_interrupt_window = 0;
		unhalt(0);
	}
	return 0;
}

static void
iohandler(struct kvm_run *run)
{
	int len;
	u32int i, count;
	u32int vval;
	u8int *datap;
	u16int port;

	port = run->io.port;
	len = run->io.size;
	count = run->io.count;
	if (run->io.direction == KVM_EXIT_IO_IN) {
		for (i = 0; i < count; i++) {
			vval = io(1, port, 0, len);
			datap = (u8int*)run + run->io.data_offset;
			if (len == 1) {
				*(u8int*)datap = (u8int)vval;
			} else if (len == 2) {
				*(u16int*)datap = (u16int)vval;
			} else if (len == 4) {
				*(u32int*)datap = vval;
			} else {
				vmerror("iohandler: invalid in size %d for port %#x", len, port);
			}
			run->io.data_offset += run->io.size;
		}
	} else if (run->io.direction == KVM_EXIT_IO_OUT) {
		for (i = 0; i < count; i++) {
			datap = (u8int*)run + run->io.data_offset;
			if (len == 1) {
				vval = *(u8int*)datap;
			} else if (len == 2) {
				vval = *(u16int*)datap;
			} else if (len == 4) {
				vval = *(u32int*)datap;
			} else {
				vmerror("iohandler: invalid out size %d for port %#x", len, port);
				vval = 0;
			}
			io(0, port, vval, len);
			run->io.data_offset += run->io.size;
		}
	}
}

static void
mmiohandler(struct kvm_run *run)
{
	uint64_t p = run->mmio.phys_addr;
	size_t len = run->mmio.len;
	int is_write = run->mmio.is_write;
	if (p >= 0xb8000 && p < 0xb8000 + 4000 * 2) {
		/* VGA text mode access */
		if ((p & 1) == 0) {
			// printf("%c", run->mmio.data[0]);
			// fflush(stdout);
		}
	} else {
		printf("mmiohandler %08lx %ld %d\n", p, len, is_write);
		fflush(stdout);
	}
}

static void
irqwindowopenhandler(struct kvm_run *run)
{
	extern void unhalt(int);
	struct kvm_interrupt interrupt;
	int vec;

	run->request_interrupt_window = 0;
	unhalt(0);
	if(trigger_vec >= 0){
		vec = trigger_vec;
		trigger_vec = -1;

		interrupt.irq = vec;
		// vmdebug("int vector %02x triggered", vec);
		int r = ioctl(vcpufd, KVM_INTERRUPT, &interrupt);
		if (r != 0) {
			vmerror("interrupt failed\n");
		}
		irqack(vec);
	}
}

static void *
cpu_thread(void *data)
{
	int r;
	for(;;){
		r = ioctl(vcpufd, KVM_RUN, 0);
		if (r != 0) {
			perror("KVM_RUN");
			break;
		}

		switch (run->exit_reason) {
		case KVM_EXIT_IO:
			iohandler(run);
			break;
		case KVM_EXIT_MMIO:
			mmiohandler(run);
			break;
		case KVM_EXIT_IRQ_WINDOW_OPEN:
			irqwindowopenhandler(run);
			break;
		case KVM_EXIT_OSI:
			printf("KVM_EXIT_OSI %d\n", __LINE__);
			break;
		case KVM_EXIT_HLT:
			{
				extern void halt(void);
				// printf("KVM_EXIT_HLT %d\n", __LINE__);
				// dump_kvm_regs(vcpufd);
				// return NULL;
				halt();
			}
			break;
		case KVM_EXIT_SHUTDOWN:
			printf("KVM_EXIT_SHUTDOWN %d\n", __LINE__);
			printf("suberror=%u\n", run->internal.suberror);
			dump_kvm_regs(vcpufd);
			return NULL;
		case KVM_EXIT_FAIL_ENTRY:
			printf("KVM_EXIT_FAIL_ENTRY %d\n", __LINE__);
			dump_kvm_regs(vcpufd);
			return NULL;
		case KVM_EXIT_INTERNAL_ERROR:
			printf("KVM_EXIT_INTERNAL_ERROR %d\n", __LINE__);
			dump_kvm_regs(vcpufd);
			return NULL;
#if 0
		case KVM_EXIT_PAPR:
			printf("KVM_EXIT_PAPR %d\n", __LINE__);
			break;
#endif
		case KVM_EXIT_XEN:
			printf("KVM_EXIT_XEN %d\n", __LINE__);
			break;
		case KVM_EXIT_EPR:
			printf("KVM_EXIT_EPR %d\n", __LINE__);
			break;
		case KVM_EXIT_HYPERCALL:
			printf("KVM_EXIT_HYPERCALL %d\n", __LINE__);
			break;
#if 0
		case KVM_EXIT_TDX:
			printf("KVM_EXIT_TDX %d\n", __LINE__);
			break;
#endif
		case KVM_EXIT_X86_RDMSR:
			printf("KVM_EXIT_PAPR %d\n", __LINE__);
			break;
		case KVM_EXIT_X86_WRMSR:
			printf("KVM_EXIT_PAPR %d\n", __LINE__);
			break;
		default:
			printf("Unexpected exit reason: %d\n", run->exit_reason);
			return NULL;
		}
	}
}

void
cpu_start(void)
{
	pthread_t thread;
	int r = pthread_create(&thread, NULL, cpu_thread, NULL);
	if (r != 0) {
		perror("pthread_create");
		exit(1);
	}
}

void *
vmmalloc(uvlong sz)
{
	void *addr = mmap(0, sz, PROT_EXEC | PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	return addr;
}

void
vmxsetup()
{
	extern char *segname;

	if(segname == nil)
		segname = "vm";

	kvmfd = open("/dev/kvm", O_RDWR);
	if(kvmfd < 0)
		sysfatal("cannot open KVM file.");

	vmfd = ioctl(kvmfd, KVM_CREATE_VM, 0);
	if(vmfd < 0)
		sysfatal("cannot create VM.");
}
