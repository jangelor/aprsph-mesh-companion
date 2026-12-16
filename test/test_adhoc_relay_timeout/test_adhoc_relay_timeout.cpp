#include <gtest/gtest.h>
#include "../../examples/companion_radio/AdHocRelayTimeout.h"

// These cases validate only the extracted persistence-policy helper
// (AdHocRelayTimeout::persistedState), i.e. "does this relay call's outcome
// get remembered as indefinite ON for the next boot". They do not exercise
// MyMesh's broader persistence integration (flash writes, rollback on a
// failed save, isAdHocRelayRemembered() gating, etc.), which is not
// natively testable.

TEST(AdHocRelayTimeout, PersistedState_IndefiniteOnPersistsOn) {
  EXPECT_EQ(1u, AdHocRelayTimeout::persistedState(/*enabled=*/true, /*timed=*/false));
}

TEST(AdHocRelayTimeout, PersistedState_TimedOnPersistsOff) {
  EXPECT_EQ(0u, AdHocRelayTimeout::persistedState(/*enabled=*/true, /*timed=*/true));
}

TEST(AdHocRelayTimeout, PersistedState_OffPersistsOff) {
  EXPECT_EQ(0u, AdHocRelayTimeout::persistedState(/*enabled=*/false, /*timed=*/false));
  // timed=true with enabled=false cannot occur via setAdHocRelayEnabled()
  // (timed is only ever true when enabled is true), but the helper must
  // still resolve it to OFF rather than being undefined for that input.
  EXPECT_EQ(0u, AdHocRelayTimeout::persistedState(/*enabled=*/false, /*timed=*/true));
}

TEST(AdHocRelayTimeout, PersistedState_EnablingRememberDuringTimedSessionPersistsOff) {
  // Mirrors the formula in MyMesh::setAdHocRelayRemember(): enabling
  // relay.boot LAST while a timed session is active must persist OFF, not
  // the relay's current (temporarily-ON) runtime state.
  const bool remember_enabled = true;
  const bool relay_enabled = true;
  const bool timer_active = true;
  uint8_t next_state = remember_enabled
      ? AdHocRelayTimeout::persistedState(relay_enabled, timer_active)
      : 0;
  EXPECT_EQ(0u, next_state);
}

TEST(AdHocRelayTimeout, ValidDurations) {
  uint32_t minutes = 0;
  EXPECT_TRUE(AdHocRelayTimeout::parseMinutes("1", minutes));
  EXPECT_EQ(1u, minutes);
  EXPECT_TRUE(AdHocRelayTimeout::parseMinutes("1440", minutes));
  EXPECT_EQ(1440u, minutes);
}

TEST(AdHocRelayTimeout, InvalidDurations) {
  uint32_t minutes = 10;
  const char* invalid[] = {"", "0", "-1", "+1", "1441", "1.5", "1x",
                           " 1", "1 ", "999999999999999999999999"};
  for (const char* text : invalid) {
    EXPECT_FALSE(AdHocRelayTimeout::parseMinutes(text, minutes));
    EXPECT_EQ(10u, minutes);
  }
}

TEST(AdHocRelayTimeout, ExpiryAndRemainingTime) {
  AdHocRelayTimeout timer;
  EXPECT_FALSE(timer.active());
  EXPECT_FALSE(timer.expired(0));
  EXPECT_EQ(0u, timer.remainingSeconds(0));
  timer.start(0, 1);
  EXPECT_TRUE(timer.active());
  EXPECT_EQ(60u, timer.remainingSeconds(0));
  EXPECT_EQ(1u, timer.remainingSeconds(59999));
  EXPECT_FALSE(timer.expired(59999));
  EXPECT_TRUE(timer.expired(60000));
  EXPECT_EQ(0u, timer.remainingSeconds(60000));
}

TEST(AdHocRelayTimeout, CancellationAndRenewal) {
  AdHocRelayTimeout timer;
  timer.start(100, 1);
  timer.start(30100, 2);
  EXPECT_FALSE(timer.expired(60100));
  EXPECT_EQ(90u, timer.remainingSeconds(60100));
  EXPECT_TRUE(timer.expired(150100));
  timer.cancel();
  EXPECT_FALSE(timer.active());
  EXPECT_FALSE(timer.expired(150100));
  EXPECT_EQ(0u, timer.remainingSeconds(150100));
}

TEST(AdHocRelayTimeout, MillisRollover) {
  AdHocRelayTimeout timer;
  const uint32_t start = UINT32_MAX - 29999u;
  timer.start(start, 1);
  EXPECT_FALSE(timer.expired(29999u));
  EXPECT_EQ(1u, timer.remainingSeconds(29999u));
  EXPECT_TRUE(timer.expired(30000u));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
