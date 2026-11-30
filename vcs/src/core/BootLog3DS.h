#pragma once

// reVCS bring-up log: sdmc:/3ds/revcs/boot.log records each loading stage with
// the time since boot and free memory, and boot_stdout.log captures stdout
// (librw prints its last words there before svcBreak). Each line is flushed
// to the SD card at once, so the log survives a crash or a hang.
#ifdef REVCS_3DS_BUILD
void BootLogOpen(void);
void BootLog(const char *fmt, ...)
#ifdef __GNUC__
	__attribute__((format(printf, 1, 2)))
#endif
	;
#else
static inline void BootLogOpen(void) {}
static inline void BootLog(const char *, ...) {}
#endif
