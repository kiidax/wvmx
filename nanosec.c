#include <u.h>
#include <libc.h>
#include <time.h>

#define Nsec 1000000000ULL

uvlong
nanosec(void)
{
	static clock_t xstart;
	clock_t x;

	if(xstart == 0){
		xstart = clock();
		return 0;
	}
	x = clock();
	x -= xstart;

	uvlong q = x / CLOCKS_PER_SEC;
	uvlong r = x % CLOCKS_PER_SEC;

	return q*Nsec + r*Nsec/CLOCKS_PER_SEC;
}
