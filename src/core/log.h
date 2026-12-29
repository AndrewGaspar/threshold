#pragma once
#include <cstdarg>

namespace th {

// One log file per run (<id> = TH_ID): %QUIVER_LAB_RUN_DIR%\<id>.log in the lab (a fresh folder per
// launch), else <id>.log next to the game exe. Thread-safe, flushed per line.
void log_init();
void logf(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
void vlogf(const char* fmt, va_list ap);

}  // namespace th

#define TH_LOG(...) ::th::logf(__VA_ARGS__)
