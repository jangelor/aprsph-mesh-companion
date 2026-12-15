#include "../../src/helpers/ui/aprsph/PairingPinPrivacy.h"
#include <cassert>
#include <cstdio>

using aprsph::visiblePairingPin;
static_assert(visiblePairingPin(654321, 0) == 654321, "show first pairing PIN");
static_assert(visiblePairingPin(654321, 654321) == 0, "hide custom PIN");
static_assert(visiblePairingPin(0, 0) == 0, "BLE disabled");
int main() {
  const uint32_t active = 654321;
  const uint32_t custom = 234567;
  const auto initial = visiblePairingPin(active, 0);
  assert(visiblePairingPin(initial, custom) == 0); // save while running
  const auto hidden = visiblePairingPin(custom, custom);
  assert(visiblePairingPin(hidden, 0) == 0); // clear before restart
  assert(visiblePairingPin(active, 0) == active); // restart in automatic mode
  assert(visiblePairingPin(0, custom) == 0);
  std::puts("Pairing PIN privacy tests passed");
}
