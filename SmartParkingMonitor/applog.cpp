#include <Arduino.h>
#include <stdarg.h>
#include "applog.h"

void logEvent(const char* tag, const char* fmt, ...) {
  char msg[192];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof(msg), fmt, args);
  va_end(args);
  Serial.printf("[%10lu ms] [%-6s] %s\n", static_cast<unsigned long>(millis()), tag, msg);
}
