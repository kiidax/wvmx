#include <windows.h>
#include <winhvplatform.h>
#include <winhvemulation.h>
#include <u.h>
#include <libc.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dat.h"
#include "fns.h"

#define VCPU_ID 0
#define MULTIBOOT_MAGIC 0x1BADB002

WHV_PARTITION_HANDLE partition = NULL;
WHV_EMULATOR_HANDLE emulator = NULL;

CRITICAL_SECTION pic_lock;

int trigger_vec = 0;
int request_interrupt_window = 0;

int
setmemregion(int slot, uvlong start, uvlong end, void *addr)
{
	HRESULT hr;
	vmdebug("setmemregion: slot=%u start=%#llx end=%#llx addr=%#llx",
		slot, (uvlong)start, (uvlong)end, (uintptr_t)addr);
	hr = WHvMapGpaRange(
		partition,
		addr,
		start,
		end,
		WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite | WHvMapGpaRangeFlagExecute);
	if(FAILED(hr))
		return -1;
	return 0;
}

static HRESULT CALLBACK
io_port_callback(VOID *Context, WHV_EMULATOR_IO_ACCESS_INFO *IoAccess)
{
	USED(Context);
	int isin = (IoAccess->Direction == 0);
	u16int port = IoAccess->Port;
	int sz = IoAccess->AccessSize;

	EnterCriticalSection(&pic_lock);
	if(isin)
		IoAccess->Data = io(1, port, 0, sz);
	else
		io(0, port, IoAccess->Data, sz);
	LeaveCriticalSection(&pic_lock);
	return S_OK;
}

static HRESULT CALLBACK
memory_callback(VOID *Context, WHV_EMULATOR_MEMORY_ACCESS_INFO *MemoryAccess)
{
	USED(Context);
	u8int *addr = gptr(MemoryAccess->GpaAddress, MemoryAccess->AccessSize);
	if(addr != nil){
		if(MemoryAccess->Direction == 0)
			memcpy(MemoryAccess->Data, addr, MemoryAccess->AccessSize);
		else
			memcpy(addr, MemoryAccess->Data, MemoryAccess->AccessSize);
	}else{
		addr = (u8int*)MemoryAccess->GpaAddress;
		size_t len = MemoryAccess->AccessSize;
		int is_write = MemoryAccess->Direction != 0;
		if(!is_write)
			memset(MemoryAccess->Data, 0, sizeof(MemoryAccess->Data));
		vmdebug("memory_callback %08llx %zu %d", (uvlong)addr, len, is_write);
	}
	return S_OK;
}

static HRESULT CALLBACK
get_vp_registers_callback(
	VOID *Context,
	const WHV_REGISTER_NAME *RegisterNames,
	UINT32 RegisterCount,
	WHV_REGISTER_VALUE *RegisterValues)
{
	USED(Context);
	return WHvGetVirtualProcessorRegisters(
		partition, VCPU_ID, RegisterNames, RegisterCount, RegisterValues);
}

static HRESULT CALLBACK
set_vp_registers_callback(
	VOID *Context,
	const WHV_REGISTER_NAME *RegisterNames,
	UINT32 RegisterCount,
	const WHV_REGISTER_VALUE *RegisterValues)
{
	USED(Context);
	return WHvSetVirtualProcessorRegisters(
		partition, VCPU_ID, RegisterNames, RegisterCount, RegisterValues);
}

static HRESULT CALLBACK
translate_gva_page_callback(
	VOID *Context,
	WHV_GUEST_VIRTUAL_ADDRESS Gva,
	WHV_TRANSLATE_GVA_FLAGS TranslateFlags,
	WHV_TRANSLATE_GVA_RESULT_CODE *TranslationResult,
	WHV_GUEST_PHYSICAL_ADDRESS *Gpa)
{
	USED(Context);
	WHV_TRANSLATE_GVA_RESULT result;
	HRESULT hr = WHvTranslateGva(partition, VCPU_ID, Gva, TranslateFlags, &result, Gpa);
	if(SUCCEEDED(hr))
		*TranslationResult = result.ResultCode;
	return hr;
}

static void
set_code_segment(WHV_X64_SEGMENT_REGISTER *s)
{
	memset(s, 0, sizeof(*s));
	s->Base = 0;
	s->Selector = 0x08;
	s->Limit = 0xFFFFFFFF;
	s->SegmentType = 0x0b;
	s->NonSystemSegment = 1;
	s->DescriptorPrivilegeLevel = 0;
	s->Present = 1;
	s->Long = 0;
	s->Default = 1;
	s->Granularity = 1;
}

static void
set_data_segment(WHV_X64_SEGMENT_REGISTER *s)
{
	memset(s, 0, sizeof(*s));
	s->Base = 0;
	s->Selector = 0x10;
	s->Limit = 0xFFFFFFFF;
	s->SegmentType = 0x03;
	s->NonSystemSegment = 1;
	s->DescriptorPrivilegeLevel = 0;
	s->Present = 1;
	s->Long = 0;
	s->Default = 1;
	s->Granularity = 1;
}

void *
vmmalloc(uvlong sz)
{
	return VirtualAlloc(NULL, sz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

void
vmxsetup()
{
	extern char *segname;
	WHV_CAPABILITY cap;
	UINT32 written;
	HRESULT hr;
	WHV_PARTITION_PROPERTY prop;
	UINT32 cpuid_exit_list[] = { 1 };

	if(segname == nil)
		segname = "vm";

	InitializeCriticalSection(&pic_lock);

	memset(&cap, 0, sizeof(cap));
	hr = WHvGetCapability(
		WHvCapabilityCodeHypervisorPresent,
		&cap,
		sizeof(cap),
		&written);
	if(FAILED(hr) || !cap.HypervisorPresent)
		sysfatal("Hypervisor not present (hr=0x%08lx)", (unsigned long)hr);

	hr = WHvCreatePartition(&partition);
	if(FAILED(hr))
		sysfatal("WHvCreatePartition failed: 0x%08lx", (unsigned long)hr);

	memset(&prop, 0, sizeof(prop));
	prop.ProcessorCount = 1;
	hr = WHvSetPartitionProperty(
		partition,
		WHvPartitionPropertyCodeProcessorCount,
		&prop,
		sizeof(prop));
	if(FAILED(hr))
		sysfatal("WHvSetPartitionProperty(ProcessorCount) failed: 0x%08lx", (unsigned long)hr);

	memset(&prop, 0, sizeof(prop));
	prop.LocalApicEmulationMode = WHvX64LocalApicEmulationModeNone;
	hr = WHvSetPartitionProperty(
		partition,
		WHvPartitionPropertyCodeLocalApicEmulationMode,
		&prop,
		sizeof(prop));
	if(FAILED(hr))
		sysfatal("WHvSetPartitionProperty(LocalApicEmulationMode) failed: 0x%08lx", (unsigned long)hr);

	memset(&prop, 0, sizeof(prop));
	prop.ExtendedVmExits.X64CpuidExit = 1;
	hr = WHvSetPartitionProperty(
		partition,
		WHvPartitionPropertyCodeExtendedVmExits,
		&prop,
		sizeof(prop));
	if(FAILED(hr))
		sysfatal("WHvSetPartitionProperty(ExtendedVmExits) failed: 0x%08lx", (unsigned long)hr);

	hr = WHvSetPartitionProperty(
		partition,
		WHvPartitionPropertyCodeCpuidExitList,
		cpuid_exit_list,
		sizeof(cpuid_exit_list));
	if(FAILED(hr))
		sysfatal("WHvSetPartitionProperty(CpuidExitList) failed: 0x%08lx", (unsigned long)hr);

	hr = WHvSetupPartition(partition);
	if(FAILED(hr))
		sysfatal("WHvSetupPartition failed: 0x%08lx", (unsigned long)hr);
}

int
ctl_irq(int n)
{
	int need_cancel = 0;
	// printf("trigger_irq: irq=%d\n", n);
	EnterCriticalSection(&pic_lock);
	if(n >= 0){
		trigger_vec = n;
		if(!request_interrupt_window){
			request_interrupt_window = 1;
			need_cancel = 1;
		}
	}
	LeaveCriticalSection(&pic_lock);

	if(n >= 0){
		WHV_REGISTER_NAME name = WHvX64RegisterDeliverabilityNotifications;
		WHV_REGISTER_VALUE val;
		memset(&val, 0, sizeof(val));
		val.DeliverabilityNotifications.InterruptNotification = 1;
		HRESULT hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, &name, 1, &val);
		if(FAILED(hr)){
			vmerror("deliverability notification failed: 0x%08lx", (unsigned long)hr);
			return 1;
		}
	}

	if(need_cancel){
		WHvCancelRunVirtualProcessor(partition, VCPU_ID, 0);
	}
	return 0;
}

int
cpu_init(uint32_t entry_addr, uint32_t bi_addr)
{
	WHV_REGISTER_NAME names[11];
	WHV_REGISTER_VALUE values[11];
	int i;
	HRESULT hr;

	hr = WHvCreateVirtualProcessor(partition, VCPU_ID, 0);
	if(FAILED(hr)){
		vmerror("WHvCreateVirtualProcessor failed: 0x%08lx", (unsigned long)hr);
		return -1;
	}

	names[0] = WHvX64RegisterCr0;
	memset(values, 0, sizeof(values));
	hr = WHvGetVirtualProcessorRegisters(partition, VCPU_ID, names, 1, values);
	if(FAILED(hr)){
		vmerror("WHvGetVirtualProcessorRegisters(Cr0) failed: 0x%08lx", (unsigned long)hr);
		return -1;
	}

	u64int cr0_val = values[0].Reg64;
	memset(values, 0, sizeof(values));
	i = 0;
	names[i] = WHvX64RegisterCr0,
	values[i++].Reg64 = cr0_val | (1ULL << 0);
	names[i] = WHvX64RegisterCs,
	set_code_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterDs,
	set_data_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterEs,
	set_data_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterFs,
	set_data_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterGs,
	set_data_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterSs,
	set_data_segment(&values[i++].Segment);
	names[i] = WHvX64RegisterRax,
	values[i++].Reg64 = MULTIBOOT_MAGIC;
	names[i] = WHvX64RegisterRbx,
	values[i++].Reg64 = bi_addr;
	names[i] = WHvX64RegisterRip,
	values[i++].Reg64 = entry_addr;
	names[i] = WHvX64RegisterRflags,
	values[i++].Reg64 = 0x02;

	hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, names, i, values);
	if(FAILED(hr)){
		vmerror("WHvSetVirtualProcessorRegisters failed: 0x%08lx", (unsigned long)hr);
		return -1;
	}

	WHV_EMULATOR_CALLBACKS callbacks;
	memset(&callbacks, 0, sizeof(callbacks));
	callbacks.Size = sizeof(callbacks);
	callbacks.WHvEmulatorIoPortCallback = io_port_callback;
	callbacks.WHvEmulatorMemoryCallback = memory_callback;
	callbacks.WHvEmulatorGetVirtualProcessorRegisters = get_vp_registers_callback;
	callbacks.WHvEmulatorSetVirtualProcessorRegisters = set_vp_registers_callback;
	callbacks.WHvEmulatorTranslateGvaPage = translate_gva_page_callback;

	hr = WHvEmulatorCreateEmulator(&callbacks, &emulator);
	if(FAILED(hr)){
		vmerror("WHvEmulatorCreateEmulator failed: 0x%08lx", (unsigned long)hr);
		return -1;
	}

	return 0;
}

void
dump_whv_segment(const char *name, const WHV_X64_SEGMENT_REGISTER *s)
{
	printf("%s: base=%016llx limit=%08x selector=%04x type=%01x\n",
		name, (unsigned long long)s->Base, s->Limit, s->Selector, s->SegmentType);
	printf("  present=%01x dpl=%01x db=%01x s=%01x l=%01x g=%01x avl=%01x\n",
		s->Present, s->DescriptorPrivilegeLevel, s->Default, s->NonSystemSegment,
		s->Long, s->Granularity, s->Available);
}

void
dump_whv_regs(void)
{
	const WHV_REGISTER_NAME names[] = {
		WHvX64RegisterRax, WHvX64RegisterRbx, WHvX64RegisterRcx, WHvX64RegisterRdx,
		WHvX64RegisterRsi, WHvX64RegisterRdi, WHvX64RegisterRsp, WHvX64RegisterRbp,
		WHvX64RegisterR8,  WHvX64RegisterR9,  WHvX64RegisterR10, WHvX64RegisterR11,
		WHvX64RegisterR12, WHvX64RegisterR13, WHvX64RegisterR14, WHvX64RegisterR15,
		WHvX64RegisterRip, WHvX64RegisterRflags,
		WHvX64RegisterCs,  WHvX64RegisterDs,  WHvX64RegisterEs,  WHvX64RegisterFs,
		WHvX64RegisterGs,  WHvX64RegisterSs,  WHvX64RegisterTr,
		WHvX64RegisterCr0, WHvX64RegisterCr3, WHvX64RegisterCr4, WHvX64RegisterEfer,
	};
	enum { COUNT = sizeof(names) / sizeof(names[0]) };
	WHV_REGISTER_VALUE vals[COUNT];
	memset(vals, 0, sizeof(vals));

	HRESULT hr = WHvGetVirtualProcessorRegisters(partition, VCPU_ID, names, COUNT, vals);
	if(FAILED(hr)){
		printf("dump_whv_regs failed: 0x%08lx\n", (unsigned long)hr);
		return;
	}

	printf("rax=%016llx rbx=%016llx rcx=%016llx rdx=%016llx\n",
		(unsigned long long)vals[0].Reg64, (unsigned long long)vals[1].Reg64,
		(unsigned long long)vals[2].Reg64, (unsigned long long)vals[3].Reg64);
	printf("rsi=%016llx rdi=%016llx rsp=%016llx rbp=%016llx\n",
		(unsigned long long)vals[4].Reg64, (unsigned long long)vals[5].Reg64,
		(unsigned long long)vals[6].Reg64, (unsigned long long)vals[7].Reg64);
	printf("r8 =%016llx r9 =%016llx r10=%016llx r11=%016llx\n",
		(unsigned long long)vals[8].Reg64, (unsigned long long)vals[9].Reg64,
		(unsigned long long)vals[10].Reg64, (unsigned long long)vals[11].Reg64);
	printf("r12=%016llx r13=%016llx r14=%016llx r15=%016llx\n",
		(unsigned long long)vals[12].Reg64, (unsigned long long)vals[13].Reg64,
		(unsigned long long)vals[14].Reg64, (unsigned long long)vals[15].Reg64);
	printf("rip=%016llx rflags=%016llx\n",
		(unsigned long long)vals[16].Reg64, (unsigned long long)vals[17].Reg64);
	printf("cr0=%016llx cr3=%016llx cr4=%016llx efer=%016llx\n",
		(unsigned long long)vals[25].Reg64, (unsigned long long)vals[26].Reg64,
		(unsigned long long)vals[27].Reg64, (unsigned long long)vals[28].Reg64);

	dump_whv_segment("cs", &vals[18].Segment);
	dump_whv_segment("ds", &vals[19].Segment);
	dump_whv_segment("es", &vals[20].Segment);
	dump_whv_segment("fs", &vals[21].Segment);
	dump_whv_segment("gs", &vals[22].Segment);
	dump_whv_segment("ss", &vals[23].Segment);
	dump_whv_segment("tr", &vals[24].Segment);
	fflush(stdout);
}

static DWORD WINAPI
cpu_thread(LPVOID data)
{
	(void)data;
	WHV_RUN_VP_EXIT_CONTEXT context;
	int delivery_notif_set = 0;
	int window_open = 0;

	while (1){
#if 0
		int pending = 0;
		int vec = 0;
		EnterCriticalSection(&pic_lock);
		if(request_interrupt_window){
			pending = 1;
			if(window_open){
				vec = trigger_vec;
				request_interrupt_window = 0;
			}
		}
		LeaveCriticalSection(&pic_lock);

		if(pending && window_open){
			WHV_REGISTER_NAME name = WHvRegisterPendingInterruption;
			WHV_REGISTER_VALUE val;
			memset(&val, 0, sizeof(val));
			val.PendingInterruption.InterruptionPending = 1;
			val.PendingInterruption.InterruptionType = WHvX64PendingInterrupt;
			val.PendingInterruption.InterruptionVector = (UINT32)vec;
			HRESULT hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, &name, 1, &val);
			if(FAILED(hr)){
				printf("interrupt failed: 0x%08lx\n", (unsigned long)hr);
				fflush(stdout);
				return 1;
			}
			window_open = 0;
			delivery_notif_set = 0;
		} else if(pending && !delivery_notif_set){
			WHV_REGISTER_NAME name = WHvX64RegisterDeliverabilityNotifications;
			WHV_REGISTER_VALUE val;
			memset(&val, 0, sizeof(val));
			val.DeliverabilityNotifications.InterruptNotification = 1;
			HRESULT hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, &name, 1, &val);
			if(FAILED(hr)){
				printf("deliverability notification failed: 0x%08lx\n", (unsigned long)hr);
				fflush(stdout);
				return 1;
			}
			delivery_notif_set = 1;
		} else if(!pending){
			window_open = 0;
		}
#endif
		memset(&context, 0, sizeof(context));
		HRESULT hr = WHvRunVirtualProcessor(partition, VCPU_ID, &context, sizeof(context));
		if(FAILED(hr))
			sysfatal("WHvRunVirtualProcessor failed: 0x%08lx", (unsigned long)hr);

		switch (context.ExitReason){
		case WHvRunVpExitReasonNone:
			break;
		case WHvRunVpExitReasonX64IoPortAccess:
			{
				WHV_EMULATOR_STATUS status;
				hr = WHvEmulatorTryIoEmulation(
					emulator,
					NULL,
					&context.VpContext,
					&context.IoPortAccess,
					&status);
				if(FAILED(hr) || !status.EmulationSuccessful){
					printf("IO emulation failed: hr=0x%08lx status=0x%08x port=0x%04x\n",
						(unsigned long)hr, status.AsUINT32,
						context.IoPortAccess.PortNumber);
					dump_whv_regs();
					return 1;
				}
			}
			break;
		case WHvRunVpExitReasonMemoryAccess:
			{
				if(context.MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessExecute){
					printf("MMIO execute fault: rip=0x%016llx gpa=0x%016llx gva=0x%016llx\n",
						(unsigned long long)context.VpContext.Rip,
						(unsigned long long)context.MemoryAccess.Gpa,
						(unsigned long long)context.MemoryAccess.Gva);
					dump_whv_regs();
					return 1;
				}
				WHV_EMULATOR_STATUS status;
				hr = WHvEmulatorTryMmioEmulation(
					emulator,
					NULL,
					&context.VpContext,
					&context.MemoryAccess,
					&status);
				if(FAILED(hr) || !status.EmulationSuccessful){
					printf("MMIO emulation failed: hr=0x%08lx status=0x%08x gpa=0x%016llx\n",
						(unsigned long)hr, status.AsUINT32,
						(unsigned long long)context.MemoryAccess.Gpa);
					dump_whv_regs();
					return 1;
				}
			}
			break;
		case WHvRunVpExitReasonX64InterruptWindow:
			window_open = 1;
			delivery_notif_set = 0;
			// printf("WHvRunVpExitReasonX64InterruptWindow %d\n", __LINE__);
			WHV_REGISTER_NAME name = WHvRegisterPendingInterruption;
			WHV_REGISTER_VALUE val;
			memset(&val, 0, sizeof(val));
			val.PendingInterruption.InterruptionPending = 1;
			val.PendingInterruption.InterruptionType = WHvX64PendingInterrupt;
			val.PendingInterruption.InterruptionVector = (UINT32)trigger_vec;
			HRESULT hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, &name, 1, &val);
			if(FAILED(hr)){
				printf("interrupt failed: 0x%08lx\n", (unsigned long)hr);
				fflush(stdout);
				return 1;
			}
			irqack(trigger_vec);
			break;
		case WHvRunVpExitReasonX64Cpuid:
			{
				WHV_REGISTER_NAME names[5] = {
					WHvX64RegisterRax,
					WHvX64RegisterRbx,
					WHvX64RegisterRcx,
					WHvX64RegisterRdx,
					WHvX64RegisterRip,
				};
				WHV_REGISTER_VALUE vals[5];
				memset(vals, 0, sizeof(vals));
				vals[0].Reg64 = context.CpuidAccess.DefaultResultRax;
				vals[1].Reg64 = context.CpuidAccess.DefaultResultRbx;
				vals[2].Reg64 = context.CpuidAccess.DefaultResultRcx;
				vals[3].Reg64 = context.CpuidAccess.DefaultResultRdx;
				if((uint32_t)context.CpuidAccess.Rax == 1){
					vals[3].Reg64 &= ~(1ULL << 12); // disable MTRR
				}
				uint64_t insn_len = context.VpContext.InstructionLength ? context.VpContext.InstructionLength : 2;
				vals[4].Reg64 = context.VpContext.Rip + insn_len;
				hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, names, 5, vals);
				if(FAILED(hr)){
					printf("CPUID register update failed: 0x%08lx\n", (unsigned long)hr);
					dump_whv_regs();
					return 1;
				}
			}
			break;
		case WHvRunVpExitReasonX64MsrAccess:
			{
				printf("WHvRunVpExitReasonX64MsrAccess msr=0x%08x write=%u\n",
					context.MsrAccess.MsrNumber,
					context.MsrAccess.AccessInfo.IsWrite);
				fflush(stdout);
				WHV_REGISTER_NAME names[3] = {
					WHvX64RegisterRax,
					WHvX64RegisterRdx,
					WHvX64RegisterRip,
				};
				WHV_REGISTER_VALUE vals[3];
				memset(vals, 0, sizeof(vals));
				vals[0].Reg64 = context.MsrAccess.AccessInfo.IsWrite ? context.MsrAccess.Rax : 0;
				vals[1].Reg64 = context.MsrAccess.AccessInfo.IsWrite ? context.MsrAccess.Rdx : 0;
				uint64_t insn_len = context.VpContext.InstructionLength ? context.VpContext.InstructionLength : 2;
				vals[2].Reg64 = context.VpContext.Rip + insn_len;
				hr = WHvSetVirtualProcessorRegisters(partition, VCPU_ID, names, 3, vals);
				if(FAILED(hr)){
					printf("MSR register update failed: 0x%08lx\n", (unsigned long)hr);
					return 1;
				}
			}
			break;
		case WHvRunVpExitReasonX64Halt:
			printf("WHvRunVpExitReasonX64Halt %d\n", __LINE__);
			fflush(stdout);
			Sleep(1000);
			break;
		case WHvRunVpExitReasonCanceled:
			break;
		case WHvRunVpExitReasonUnrecoverableException:
			printf("WHvRunVpExitReasonUnrecoverableException %d\n", __LINE__);
			dump_whv_regs();
			return 0;
		case WHvRunVpExitReasonInvalidVpRegisterValue:
			printf("WHvRunVpExitReasonInvalidVpRegisterValue %d\n", __LINE__);
			dump_whv_regs();
			return 0;
		case WHvRunVpExitReasonUnsupportedFeature:
			printf("WHvRunVpExitReasonUnsupportedFeature %d code=%d param=%016llx\n",
				__LINE__, context.UnsupportedFeature.FeatureCode,
				(unsigned long long)context.UnsupportedFeature.FeatureParameter);
			dump_whv_regs();
			return 0;
		case WHvRunVpExitReasonException:
			printf("WHvRunVpExitReasonException %d type=0x%02x err=0x%08x param=0x%016llx\n",
				__LINE__, context.VpException.ExceptionType,
				context.VpException.ErrorCode,
				(unsigned long long)context.VpException.ExceptionParameter);
			dump_whv_regs();
			return 0;
		case WHvRunVpExitReasonHypercall:
			printf("WHvRunVpExitReasonHypercall %d\n", __LINE__);
			fflush(stdout);
			break;
		default:
			printf("Unexpected exit reason: 0x%x\n", context.ExitReason);
			dump_whv_regs();
			return 1;
		}
	}
	return 0;
}

void
cpu_start(void)
{
	HANDLE thread = CreateThread(NULL, 0, cpu_thread, NULL, 0, NULL);
	if(thread == NULL){
		vmerror("CreateThread failed: %lu\n", GetLastError());
		exit(1);
	}
}

#if 0
void
vmxexit(void)
{
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
	WHvEmulatorDestroyEmulator(emulator);
	WHvDeleteVirtualProcessor(partition, VCPU_ID);
	WHvDeletePartition(partition);
	VirtualFree(ram_addr, 0, MEM_RELEASE);
	DeleteCriticalSection(&pic_lock);
	return 0;
}
#endif
