// Unit tests for the hardware-free firmware logic. Run on your PC with:
//   pio test -e native
#include <unity.h>
#include "debounce.h"
#include "gate_logic.h"
#include "occupancy.h"

void setUp() {}
void tearDown() {}

// ----------------------------------------------------------------------------
//  Helpers
// ----------------------------------------------------------------------------
static GateConfig testGateConfig() {
  GateConfig c;
  c.closedAngle = 0;
  c.openAngle = 90;
  c.stepDeg = 2;
  c.stepIntervalMs = 15;
  c.closeDelayMs = 2000;
  c.minPassageMs = 400;
  c.blockedFaultMs = 180000;
  return c;
}

// Runs the gate in 5 ms ticks; ORs together all events seen.
static uint16_t run(GateLogic& g, bool beam, bool mayOpen, uint32_t& now, uint32_t durationMs) {
  uint16_t all = 0;
  const uint32_t end = now + durationMs;
  while ((int32_t)(now - end) < 0) {
    now += 5;
    all |= g.update(beam, mayOpen, now);
  }
  return all;
}

// ----------------------------------------------------------------------------
//  Debouncer
// ----------------------------------------------------------------------------
void test_debounce_ignores_short_glitches() {
  Debouncer d;
  d.begin(1, 0, 75);
  for (uint32_t t = 0; t < 1000; t += 10) {
    // 40 ms glitches shorter than the 75 ms debounce
    TEST_ASSERT_FALSE(d.update((t % 100) < 40 ? 0 : 1, t));
  }
  TEST_ASSERT_EQUAL(1, d.stable);
}

void test_debounce_accepts_steady_change_after_exact_time() {
  Debouncer d;
  d.begin(1, 0, 75);
  TEST_ASSERT_FALSE(d.update(0, 100));
  TEST_ASSERT_FALSE(d.update(0, 174));
  TEST_ASSERT_TRUE(d.update(0, 175));
  TEST_ASSERT_EQUAL(0, d.stable);
  TEST_ASSERT_FALSE(d.update(0, 300));  // reports the change only once
}

void test_debounce_survives_millis_wrap() {
  Debouncer d;
  const uint32_t nearWrap = 0xFFFFFFFFu - 30;
  d.begin(1, nearWrap, 75);
  TEST_ASSERT_FALSE(d.update(0, nearWrap + 10));
  TEST_ASSERT_TRUE(d.update(0, nearWrap + 10 + 75));  // crosses 2^32
}

// ----------------------------------------------------------------------------
//  Gate state machine
// ----------------------------------------------------------------------------
void test_gate_opens_only_when_allowed() {
  GateLogic g;
  uint32_t now = 1000;
  g.begin(testGateConfig(), now);
  uint16_t ev = run(g, true, false, now, 500);
  TEST_ASSERT_TRUE(ev & GEV_DENIED);
  TEST_ASSERT_FALSE(ev & GEV_ADMITTED);
  TEST_ASSERT_EQUAL(GateState::Closed, g.state());
  TEST_ASSERT_EQUAL(0, g.angle());

  ev = run(g, true, true, now, 2000);  // space frees while car waits
  TEST_ASSERT_TRUE(ev & GEV_ADMITTED);
  TEST_ASSERT_TRUE(ev & GEV_FULLY_OPEN);
  TEST_ASSERT_EQUAL(GateState::Open, g.state());
  TEST_ASSERT_EQUAL(90, g.angle());
}

void test_gate_denied_reported_once_per_arrival() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  int denials = 0;
  for (int i = 0; i < 400; ++i) { now += 5; if (g.update(true, false, now) & GEV_DENIED) denials++; }
  TEST_ASSERT_EQUAL(1, denials);
}

void test_gate_never_closes_while_beam_blocked() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  run(g, true, true, now, 60000);  // car sits under the boom for a minute
  TEST_ASSERT_EQUAL(GateState::Open, g.state());
  TEST_ASSERT_EQUAL(90, g.angle());
}

void test_gate_closes_after_delay_and_holds_on_reblock() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  run(g, true, true, now, 2000);
  uint16_t ev = run(g, false, true, now, 1000);
  TEST_ASSERT_TRUE(ev & GEV_CLOSE_PENDING);
  TEST_ASSERT_EQUAL(GateState::WaitingToClose, g.state());
  ev = run(g, true, true, now, 100);  // next car arrives during countdown
  TEST_ASSERT_TRUE(ev & GEV_HOLD);
  TEST_ASSERT_FALSE(ev & GEV_ADMITTED);  // no double count
  TEST_ASSERT_EQUAL(GateState::Open, g.state());
  ev = run(g, false, true, now, 5000);
  TEST_ASSERT_TRUE(ev & GEV_FULLY_CLOSED);
  TEST_ASSERT_EQUAL(GateState::Closed, g.state());
  TEST_ASSERT_EQUAL(0, g.angle());
}

void test_gate_reverses_when_blocked_while_closing() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  run(g, true, true, now, 2000);
  run(g, false, true, now, 2300);  // countdown done, now closing
  TEST_ASSERT_EQUAL(GateState::Closing, g.state());
  const int angleBefore = g.angle();
  uint16_t ev = g.update(true, true, now += 5);
  TEST_ASSERT_TRUE(ev & GEV_REVERSED);
  TEST_ASSERT_FALSE(ev & GEV_ADMITTED);
  TEST_ASSERT_EQUAL(GateState::Opening, g.state());
  ev = run(g, true, true, now, 2000);
  TEST_ASSERT_TRUE(g.angle() >= angleBefore);
  TEST_ASSERT_EQUAL(GateState::Open, g.state());
}

void test_gate_counts_passage_only_for_real_transits() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  // Real passage: beam blocked through opening, clears after >= 400 ms with gate open.
  uint16_t ev = run(g, true, true, now, 1500);
  ev |= run(g, false, true, now, 100);
  TEST_ASSERT_TRUE(ev & GEV_PASSAGE);

  // Flicker while gate open: 100 ms block is not a passage.
  ev = run(g, true, true, now, 100);
  ev |= run(g, false, true, now, 50);
  TEST_ASSERT_FALSE(ev & GEV_PASSAGE);
}

void test_gate_no_passage_if_car_leaves_before_gate_opens() {
  GateLogic g;
  uint32_t now = 0;
  g.begin(testGateConfig(), now);
  uint16_t ev = run(g, true, true, now, 300);  // gate still opening (needs ~675 ms)
  TEST_ASSERT_EQUAL(GateState::Opening, g.state());
  ev |= run(g, false, true, now, 50);
  TEST_ASSERT_FALSE(ev & GEV_PASSAGE);
}

void test_gate_blocked_fault_raises_and_clears() {
  GateLogic g;
  GateConfig c = testGateConfig();
  c.blockedFaultMs = 3000;
  uint32_t now = 0;
  g.begin(c, now);
  uint16_t ev = run(g, true, true, now, 3100);
  TEST_ASSERT_TRUE(ev & GEV_BLOCKED_FAULT);
  TEST_ASSERT_TRUE(g.blockedFault());
  ev = run(g, false, true, now, 20);
  TEST_ASSERT_TRUE(ev & GEV_BLOCKED_CLEAR);
  TEST_ASSERT_FALSE(g.blockedFault());
}

// ----------------------------------------------------------------------------
//  Occupancy and reservations
// ----------------------------------------------------------------------------
void test_occupancy_counts_initial_state() {
  Occupancy o;
  const bool init[4] = {true, false, true, false};
  o.begin(4, init, 0);
  TEST_ASSERT_EQUAL(2, o.occupiedCount());
  TEST_ASSERT_EQUAL(2, o.freeCount());
  TEST_ASSERT_EQUAL(2, o.available());
}

void test_two_cars_race_for_last_slot_is_refused() {
  Occupancy o;
  const bool init[4] = {true, true, true, false};  // one free slot
  o.begin(4, init, 0);
  TEST_ASSERT_TRUE(o.reserve(100));     // car A admitted
  TEST_ASSERT_EQUAL(0, o.available());  // car B must be refused...
  TEST_ASSERT_FALSE(o.reserve(200));    // ...even though slot 4 still reads free
  TEST_ASSERT_EQUAL(1, o.freeCount());
}

void test_reservation_released_when_slot_fills() {
  Occupancy o;
  const bool init[4] = {false, false, false, false};
  o.begin(4, init, 0);
  o.reserve(0);
  TEST_ASSERT_EQUAL(3, o.available());
  const uint8_t ev = o.onSlotChanged(2, true, 5000);
  TEST_ASSERT_TRUE(ev & OEV_ENTRY_CONFIRMED);
  TEST_ASSERT_EQUAL(0, o.inTransit());
  TEST_ASSERT_EQUAL(3, o.available());
}

void test_slot_fill_without_reservation_is_not_an_entry() {
  Occupancy o;
  const bool init[2] = {false, false};
  o.begin(2, init, 0);
  TEST_ASSERT_FALSE(o.onSlotChanged(0, true, 10) & OEV_ENTRY_CONFIRMED);
}

void test_reservation_expires() {
  Occupancy o;
  const bool init[2] = {false, false};
  o.begin(2, init, 0, 90000);
  o.reserve(1000);
  TEST_ASSERT_EQUAL(OEV_NONE, o.tick(50000) & OEV_RESERVATION_EXPIRED);
  TEST_ASSERT_TRUE(o.tick(91000) & OEV_RESERVATION_EXPIRED);
  TEST_ASSERT_EQUAL(0, o.inTransit());
  TEST_ASSERT_EQUAL(2, o.available());
}

void test_reservation_expiry_survives_millis_wrap() {
  Occupancy o;
  const bool init[2] = {false, false};
  o.begin(2, init, 0, 90000);
  const uint32_t t0 = 0xFFFFFFFFu - 1000;
  o.reserve(t0);
  TEST_ASSERT_EQUAL(0, o.tick(t0 + 500) & OEV_RESERVATION_EXPIRED);  // before wrap, not expired
  TEST_ASSERT_EQUAL(0, o.tick(t0 + 50000) & OEV_RESERVATION_EXPIRED);  // after wrap, not yet
  TEST_ASSERT_TRUE(o.tick(t0 + 90001) & OEV_RESERVATION_EXPIRED);
}

void test_available_never_negative_and_reserve_blocked_when_full() {
  Occupancy o;
  const bool init[2] = {true, true};
  o.begin(2, init, 0);
  TEST_ASSERT_EQUAL(0, o.available());
  TEST_ASSERT_FALSE(o.reserve(0));
  o.onSlotChanged(0, false, 10);  // car leaves
  TEST_ASSERT_EQUAL(1, o.available());
  TEST_ASSERT_TRUE(o.reserve(20));
  TEST_ASSERT_EQUAL(0, o.available());
}

void test_flapping_slot_raises_then_clears() {
  Occupancy o;
  const bool init[1] = {false};
  o.begin(1, init, 0, 90000, 60000, 10);
  uint8_t ev = 0;
  for (int i = 0; i < 12; ++i) ev |= o.onSlotChanged(0, i % 2 == 0, 100 + i * 100);
  TEST_ASSERT_TRUE(ev & OEV_FLAP_RAISED);
  TEST_ASSERT_TRUE(o.flapping(0));
  o.tick(60001);       // window with flapping closes
  o.tick(120002);      // quiet window
  TEST_ASSERT_FALSE(o.flapping(0));
}

// ----------------------------------------------------------------------------
//  Counters day roll-over
// ----------------------------------------------------------------------------
void test_counters_roll_day() {
  Counters c;
  c.entriesToday = 5;
  TEST_ASSERT_FALSE(c.rollDay(20261130));  // first sync: keep counts
  TEST_ASSERT_EQUAL_UINT32(5, c.entriesToday);
  TEST_ASSERT_FALSE(c.rollDay(20261130));  // same day
  TEST_ASSERT_TRUE(c.rollDay(20261201));   // midnight
  TEST_ASSERT_EQUAL_UINT32(0, c.entriesToday);
  TEST_ASSERT_TRUE(c.valid());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_debounce_ignores_short_glitches);
  RUN_TEST(test_debounce_accepts_steady_change_after_exact_time);
  RUN_TEST(test_debounce_survives_millis_wrap);
  RUN_TEST(test_gate_opens_only_when_allowed);
  RUN_TEST(test_gate_denied_reported_once_per_arrival);
  RUN_TEST(test_gate_never_closes_while_beam_blocked);
  RUN_TEST(test_gate_closes_after_delay_and_holds_on_reblock);
  RUN_TEST(test_gate_reverses_when_blocked_while_closing);
  RUN_TEST(test_gate_counts_passage_only_for_real_transits);
  RUN_TEST(test_gate_no_passage_if_car_leaves_before_gate_opens);
  RUN_TEST(test_gate_blocked_fault_raises_and_clears);
  RUN_TEST(test_occupancy_counts_initial_state);
  RUN_TEST(test_two_cars_race_for_last_slot_is_refused);
  RUN_TEST(test_reservation_released_when_slot_fills);
  RUN_TEST(test_slot_fill_without_reservation_is_not_an_entry);
  RUN_TEST(test_reservation_expires);
  RUN_TEST(test_reservation_expiry_survives_millis_wrap);
  RUN_TEST(test_available_never_negative_and_reserve_blocked_when_full);
  RUN_TEST(test_flapping_slot_raises_then_clears);
  RUN_TEST(test_counters_roll_day);
  return UNITY_END();
}
