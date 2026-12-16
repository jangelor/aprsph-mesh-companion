#pragma once

#include <stdint.h>

// RAM-only timer for a temporary ad-hoc relay session.
class AdHocRelayTimeout {
  uint32_t _started_ms = 0;
  uint32_t _duration_ms = 0;

public:
  static constexpr uint32_t MAX_MINUTES = 1440;

  static bool parseMinutes(const char* text, uint32_t& minutes) {
    uint32_t value = 0;
    if (!*text) return false;
    while (*text) {
      if (*text < '0' || *text > '9') return false;
      value = value * 10 + (*text++ - '0');
      if (value > MAX_MINUTES) return false;
    }
    if (value == 0) return false;
    minutes = value;
    return true;
  }

  // Whether a relay call with this outcome should be remembered as
  // indefinite ON for the next boot (relay.boot LAST).
  //
  // A timed session always persists OFF, even if a previously persisted
  // indefinite ON state exists. This is intentional: relay.boot LAST must
  // never resurrect indefinite relay operation after a reboot that happens
  // mid-session, so a timed session cannot be allowed to leave an
  // indefinite ON behind it as its persisted state. The cost is that
  // starting a timed session on top of an existing indefinite-ON boot
  // preference overwrites that preference to OFF; the user can restore it
  // with a plain `set relay on` once the timed session ends.
  static uint8_t persistedState(bool enabled, bool timed) {
    return (enabled && !timed) ? 1 : 0;
  }

  bool active() const { return _duration_ms != 0; }

  void start(uint32_t now, uint32_t minutes) {
    _started_ms = now;
    _duration_ms = minutes * 60000UL;
  }

  void cancel() { _duration_ms = 0; }

  bool expired(uint32_t now) const {
    return active() && (uint32_t)(now - _started_ms) >= _duration_ms;
  }

  uint32_t remainingSeconds(uint32_t now) const {
    if (!active() || expired(now)) return 0;
    // Round up so an active timer never displays zero seconds.
    return (_duration_ms - (uint32_t)(now - _started_ms) + 999UL) / 1000UL;
  }
};
