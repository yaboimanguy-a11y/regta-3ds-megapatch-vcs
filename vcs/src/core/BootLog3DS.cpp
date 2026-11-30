#ifdef REVCS_3DS_BUILD
#include <3ds.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>

#include "BootLog3DS.h"

static u64 sBootTime;

void
BootLogOpen(void)
{
	sBootTime = osGetTime();
	FILE *f = fopen("sdmc:/3ds/revcs/boot.log", "w");
	if(f){
		fprintf(f, "reVCS boot log, built " __DATE__ " " __TIME__ "\n");
		fclose(f);
	}
	if(freopen("sdmc:/3ds/revcs/boot_stdout.log", "w", stdout))
		setvbuf(stdout, NULL, _IOLBF, 0);
}

void
BootLog(const char *fmt, ...)
{
	FILE *f = fopen("sdmc:/3ds/revcs/boot.log", "a");
	if(f == NULL)
		return;
	struct mallinfo mi = mallinfo();
	fprintf(f, "[%6llu ms] [linear %5lu KB free, heap %6d KB used] ",
	        (unsigned long long)(osGetTime() - sBootTime),
	        (unsigned long)(linearSpaceFree() / 1024), mi.uordblks / 1024);
	va_list va;
	va_start(va, fmt);
	vfprintf(f, fmt, va);
	va_end(va);
	fputc('\n', f);
	fclose(f);
}
#endif
