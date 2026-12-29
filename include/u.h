#define nil ((void*)0)
typedef unsigned char uchar;
typedef __UINT8_TYPE__ u8int;
typedef __UINT16_TYPE__ u16int;
typedef __UINT32_TYPE__ u32int;
typedef __UINT64_TYPE__ u64int;
typedef __UINTPTR_TYPE__ uintptr;
typedef unsigned int uint;
typedef unsigned long ulong;
typedef unsigned long long uvlong;
typedef long long vlong;
typedef u32int Rune;

#define SET(...) (__VA_ARGS__ = 0)
#define USED(...) ((void)__VA_ARGS__)
