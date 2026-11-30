#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <stdarg.h>
#include "cloud.h"
#include "ca_bundle.h"
#include "applog.h"

namespace {

// ---------------- shared state (guarded by mux) ----------------
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
TelemetrySnapshot latest;

struct QueuedEvent {
  uint32_t epoch;     // 0 if the clock was not yet synced
  uint32_t uptimeS;   // device uptime when it happened (server derives time if epoch is 0)
  EventType type;
  uint8_t detail;     // slot number (1-based) or fault bit
};
QueuedEvent ring[EVENT_QUEUE_SIZE];
uint32_t ringHead = 0;     // total events ever queued
uint32_t ringTail = 0;     // total events delivered or dropped
uint32_t ringDropped = 0;

// ---------------- task-owned state ----------------
TaskHandle_t taskHandle = nullptr;
QueueHandle_t resultQueue = nullptr;
bool isConfigured = false;
char url[161] = "";
char apiKey[81] = "";
char deviceId[33] = "lot";
char bootIdStr[9] = "";

const char* resetReasonName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "poweron";
    case ESP_RST_EXT:       return "external";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int_watchdog";
    case ESP_RST_TASK_WDT:  return "task_watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
  }
}

const char* eventName(EventType t) {
  switch (t) {
    case EventType::Boot:           return "boot";
    case EventType::EntryAdmitted:  return "entry_admitted";
    case EventType::EntryConfirmed: return "entry_confirmed";
    case EventType::EntryAbandoned: return "entry_abandoned";
    case EventType::EntryDenied:    return "entry_denied";
    case EventType::ExitPassage:    return "exit_passage";
    case EventType::SlotOccupied:   return "slot_occupied";
    case EventType::SlotFreed:      return "slot_freed";
    case EventType::GateReversed:   return "gate_reversed";
    case EventType::FaultRaised:    return "fault_raised";
    case EventType::FaultCleared:   return "fault_cleared";
  }
  return "unknown";
}

// Writes the fault name for a bit into buf.
void faultName(uint8_t bit, char* buf, size_t cap) {
  switch (bit) {
    case FAULT_ENTRANCE_IR_BLOCKED: snprintf(buf, cap, "entrance_ir_blocked"); return;
    case FAULT_EXIT_IR_BLOCKED:     snprintf(buf, cap, "exit_ir_blocked"); return;
    case FAULT_LCD_MISSING:         snprintf(buf, cap, "lcd_missing"); return;
    case FAULT_STORAGE:             snprintf(buf, cap, "storage_error"); return;
    default:
      if (bit >= FAULT_SLOT_FLAP_FIRST && bit < FAULT_SLOT_FLAP_FIRST + MAX_SLOTS) {
        snprintf(buf, cap, "slot_%u_flapping", static_cast<unsigned>(bit - FAULT_SLOT_FLAP_FIRST + 1));
      } else {
        snprintf(buf, cap, "fault_%u", static_cast<unsigned>(bit));
      }
  }
}

// Minimal bounded JSON writer (all strings we emit are known-safe identifiers).
struct JsonBuf {
  char*  buf;
  size_t cap;
  size_t len = 0;
  bool   overflow = false;
  JsonBuf(char* b, size_t c) : buf(b), cap(c) { buf[0] = '\0'; }
  void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
    if (overflow) return;
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(buf + len, cap - len, fmt, args);
    va_end(args);
    if (n < 0 || static_cast<size_t>(n) >= cap - len) { overflow = true; buf[len] = '\0'; return; }
    len += static_cast<size_t>(n);
  }
};

char jsonBuf[3072];

size_t buildPayload(const TelemetrySnapshot& s, const QueuedEvent* ev, uint8_t evCount,
                    uint32_t cloudHwm) {
  JsonBuf j(jsonBuf, sizeof(jsonBuf));
  const Counters& c = s.counters;
  j.add("{\"v\":2,\"device_id\":\"%s\",\"boot_id\":\"%s\",\"seq\":%lu,\"fw\":\"%s\",",
        deviceId, bootIdStr, static_cast<unsigned long>(s.seq), FW_VERSION);
  j.add("\"ts\":%lu,\"uptime_s\":%llu,", static_cast<unsigned long>(time(nullptr) > 1700000000 ? time(nullptr) : 0),
        static_cast<unsigned long long>(s.uptimeS));
  j.add("\"total\":%u,\"free\":%u,\"available\":%u,\"in_transit\":%u,\"slots\":[",
        s.total, s.freeSlots, s.available, s.inTransit);
  for (uint8_t i = 0; i < s.total; ++i) {
    j.add("%s{\"id\":%u,\"occupied\":%s}", i ? "," : "", i + 1, s.slots[i] ? "true" : "false");
  }
  j.add("],\"entrance_gate\":\"%s\",\"exit_gate\":\"%s\",", gateStateName(s.entrance), gateStateName(s.exit));
  j.add("\"counters\":{\"entries\":%lu,\"exits\":%lu,\"denied\":%lu,\"abandoned\":%lu,"
        "\"entrance_triggers\":%lu,\"exit_triggers\":%lu,\"day\":%lu,\"entries_today\":%lu,"
        "\"exits_today\":%lu,\"denied_today\":%lu,\"peak_occupied_today\":%lu},",
        static_cast<unsigned long>(c.entries), static_cast<unsigned long>(c.exits),
        static_cast<unsigned long>(c.denied), static_cast<unsigned long>(c.abandoned),
        static_cast<unsigned long>(c.entranceTriggers), static_cast<unsigned long>(c.exitTriggers),
        static_cast<unsigned long>(c.dayKey), static_cast<unsigned long>(c.entriesToday),
        static_cast<unsigned long>(c.exitsToday), static_cast<unsigned long>(c.deniedToday),
        static_cast<unsigned long>(c.peakOccupiedToday));
  j.add("\"health\":{\"rssi\":%ld,\"heap_free\":%lu,\"heap_min\":%lu,\"stack_hwm_loop\":%lu,"
        "\"stack_hwm_cloud\":%lu,\"reset_reason\":\"%s\",\"wifi_reconnects\":%lu,\"events_dropped\":%lu},",
        static_cast<long>(s.rssi), static_cast<unsigned long>(s.heapFree),
        static_cast<unsigned long>(s.heapMin), static_cast<unsigned long>(s.loopStackHwm),
        static_cast<unsigned long>(cloudHwm), resetReasonName(),
        static_cast<unsigned long>(s.wifiReconnects), static_cast<unsigned long>(ringDropped));
  j.add("\"faults\":[");
  bool first = true;
  char name[24];
  for (uint8_t b = 0; b < 32; ++b) {
    if (s.faults & faultMask(b)) {
      faultName(b, name, sizeof(name));
      j.add("%s\"%s\"", first ? "" : ",", name);
      first = false;
    }
  }
  j.add("],\"events\":[");
  for (uint8_t i = 0; i < evCount; ++i) {
    const QueuedEvent& e = ev[i];
    j.add("%s{\"t\":%lu,\"up\":%lu,\"type\":\"%s\"", i ? "," : "",
          static_cast<unsigned long>(e.epoch), static_cast<unsigned long>(e.uptimeS), eventName(e.type));
    if (e.type == EventType::FaultRaised || e.type == EventType::FaultCleared) {
      faultName(e.detail, name, sizeof(name));
      j.add(",\"code\":\"%s\"}", name);
    } else if (e.detail) {
      j.add(",\"slot\":%u}", e.detail);
    } else {
      j.add("}");
    }
  }
  j.add("]}");
  return j.overflow ? 0 : j.len;
}

void reportResult(bool ok, int code, uint32_t pushes, uint32_t fails, uint8_t sent) {
  if (!resultQueue) return;
  PushResult r{ok, static_cast<int16_t>(code), pushes, fails, sent};
  xQueueSend(resultQueue, &r, 0);  // drop if Core 1 has not drained; logging only
}

void uploaderTask(void*) {
  esp_task_wdt_add(nullptr);

  WiFiClientSecure client;
  if (CLOUD_TLS_INSECURE_DEBUG) {
    client.setInsecure();
  } else {
    client.setCACert(ROOT_CA_BUNDLE);
  }
  client.setHandshakeTimeout(CLOUD_TLS_HANDSHAKE_S);
  HTTPClient http;
  http.setReuse(true);                         // keep-alive: one TLS handshake, many requests
  http.setConnectTimeout(CLOUD_CONNECT_TIMEOUT_MS);
  http.setTimeout(CLOUD_HTTP_TIMEOUT_MS);

  uint32_t lastDeliveredSeq = 0;
  uint32_t pushCount = 0;
  uint32_t consecutiveFailures = 0;
  uint32_t retryAtMs = 0;
  TelemetrySnapshot snap;
  QueuedEvent batch[EVENTS_PER_PUSH];

  for (;;) {
    esp_task_wdt_reset();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    esp_task_wdt_reset();

    if (!isConfigured || WiFi.status() != WL_CONNECTED) continue;
    const uint32_t now = millis();
    if (retryAtMs && (int32_t)(now - retryAtMs) < 0) continue;

    // Copy snapshot + a batch of events (plain memory copies only).
    uint32_t batchFrom = 0;
    uint8_t batchCount = 0;
    portENTER_CRITICAL(&mux);
    snap = latest;
    batchFrom = ringTail;
    const uint32_t pending = ringHead - ringTail;
    batchCount = static_cast<uint8_t>(pending > EVENTS_PER_PUSH ? EVENTS_PER_PUSH : pending);
    for (uint8_t i = 0; i < batchCount; ++i) batch[i] = ring[(batchFrom + i) % EVENT_QUEUE_SIZE];
    portEXIT_CRITICAL(&mux);

    if (snap.seq == lastDeliveredSeq && batchCount == 0) continue;  // nothing new

    const uint32_t hwm = uxTaskGetStackHighWaterMark(nullptr);
    const size_t len = buildPayload(snap, batch, batchCount, hwm);
    if (len == 0) {
      logEvent("CLOUD", "ERROR: payload buffer overflow");
      continue;
    }

    int code = -1;
    if (http.begin(client, url)) {
      http.addHeader("Content-Type", "application/json");
      http.addHeader("X-API-Key", apiKey);
      code = http.POST(reinterpret_cast<uint8_t*>(jsonBuf), len);
      http.end();  // with setReuse(true) the TLS connection stays open
    }
    esp_task_wdt_reset();

    // 2xx = stored; 409 = server already has this or newer data (duplicate after a lost reply).
    const bool delivered = (code >= 200 && code < 300) || code == 409;
    if (delivered) {
      lastDeliveredSeq = snap.seq;
      pushCount++;
      consecutiveFailures = 0;
      retryAtMs = 0;
      portENTER_CRITICAL(&mux);
      const uint32_t newTail = batchFrom + batchCount;
      if ((int32_t)(newTail - ringTail) > 0) ringTail = newTail;  // ring may have dropped meanwhile
      const bool more = ringHead != ringTail;
      portEXIT_CRITICAL(&mux);
      reportResult(true, code, pushCount, 0, batchCount);
      if (more) xTaskNotifyGive(taskHandle);  // flush the rest of the backlog promptly
    } else {
      consecutiveFailures++;
      uint32_t wait = 1000UL << (consecutiveFailures > 5 ? 5 : consecutiveFailures - 1);
      if (wait > CLOUD_RETRY_MAX_MS) wait = CLOUD_RETRY_MAX_MS;
      retryAtMs = millis() + wait;
      if (retryAtMs == 0) retryAtMs = 1;
      if (consecutiveFailures % CLOUD_RESET_CLIENT_AFTER == 0) client.stop();  // fresh TLS session
      reportResult(false, code, pushCount, consecutiveFailures, 0);
    }
  }
}

void sanitizeId(char* s) {
  for (; *s; ++s) {
    char c = *s;
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) c = '-';
    *s = c;
  }
}
}  // namespace

namespace Cloud {

void begin(const DeviceSettings& s) {
  copyStr(url, sizeof(url), s.url);
  copyStr(apiKey, sizeof(apiKey), s.apiKey);
  copyStr(deviceId, sizeof(deviceId), s.deviceId[0] ? s.deviceId : "lot");
  sanitizeId(deviceId);
  snprintf(bootIdStr, sizeof(bootIdStr), "%08lx", static_cast<unsigned long>(esp_random()));
  isConfigured = s.cloudReady();

  if (!isConfigured) {
    logEvent("CLOUD", "WARN: telemetry URL / API key not set - uploads disabled (use setup portal)");
  } else {
    logEvent("CLOUD", "Target %s | device '%s' | boot %s | TLS %s", url, deviceId, bootIdStr,
             CLOUD_TLS_INSECURE_DEBUG ? "UNVERIFIED (debug)" : "verified");
  }
  resultQueue = xQueueCreate(8, sizeof(PushResult));
  xTaskCreatePinnedToCore(uploaderTask, "CloudUpload", CLOUD_TASK_STACK, nullptr, 1, &taskHandle, 0);
}

bool configured() { return isConfigured; }
const char* bootId() { return bootIdStr; }

void publish(TelemetrySnapshot& snap) {
  portENTER_CRITICAL(&mux);
  snap.seq = latest.seq + 1;
  latest = snap;
  portEXIT_CRITICAL(&mux);
  if (taskHandle) xTaskNotifyGive(taskHandle);
}

void pushEvent(EventType type, uint8_t detail, uint64_t uptimeS, uint32_t epoch) {
  const QueuedEvent e{epoch, static_cast<uint32_t>(uptimeS), type, detail};
  portENTER_CRITICAL(&mux);
  if (ringHead - ringTail >= EVENT_QUEUE_SIZE) {  // full: drop oldest
    ringTail++;
    ringDropped++;
  }
  ring[ringHead % EVENT_QUEUE_SIZE] = e;
  ringHead++;
  portEXIT_CRITICAL(&mux);
}

bool pollResult(PushResult& out) {
  return resultQueue && xQueueReceive(resultQueue, &out, 0) == pdTRUE;
}

uint32_t taskStackHwm() { return taskHandle ? uxTaskGetStackHighWaterMark(taskHandle) : 0; }
uint32_t droppedEvents() { return ringDropped; }

}  // namespace Cloud
