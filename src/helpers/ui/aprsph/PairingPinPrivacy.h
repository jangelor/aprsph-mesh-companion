#pragma once
#include <stdint.h>

namespace aprsph {
// Zero is the existing UI sentinel for no visible pairing code.
// Use once at boot and again when rendering, so a newly saved custom
// PIN is hidden, and clearing it cannot reveal a previously hidden PIN
// until the BLE interface is restarted with a new active PIN.
constexpr uint32_t visiblePairingPin(uint32_t active_pin, uint32_t saved_pin) {
  return saved_pin == 0 ? active_pin : 0;
}
}
