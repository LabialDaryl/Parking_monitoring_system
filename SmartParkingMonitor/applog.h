// applog.h — timestamped serial logging shared by all modules.
#pragma once

void logEvent(const char* tag, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
