# APRSPH MESH Companion v0.5.7-alpha9.4.9

Experimental T114 companion checkpoint on the MeshCore 1.19 integration tree. Preserve upstream copyright and license notices; consult the original repository license before redistribution. This is a development checkpoint, not a stable or security-certified release.

## Changes in the T114 development series

- Color TFT dashboard, persistent portrait/landscape orientation, clock and timezone, directional SNR meters, and manual link scans without a UI cooldown.
- Quick Actions, standalone recipient selection, grouped-letter text entry, presets, predictive suggestions, favorites, and configurable gestures.
- Single-button Morse composer with punctuation, prosigns, configurable WPM and Farnsworth spacing, automatic word spacing, long-hold repeated backspace, interrupt-driven button capture with polling fallback, and optional relative-duration Rhythm decoding (default for new preferences).
- Persistent UI preferences, favorite recipients and reusable custom presets; nested Morse settings and editing menus, with Review / Done near the top.

## Validation and limits

The archived desktop input tests pass. Full Alpha 9.4.9 embedded compilation and physical validation are not established by these tests. Earlier T114 builds were tested on Rev 2.1 hardware; Alpha 6 and 8.1 are known bootable fallback points. Persistent message journal restoration is deliberately disabled after the Alpha 9 startup regression. Pending messages, incoming preview history and unfinished drafts are RAM-only. Security audit, flash protection and broader hardening are ongoing; no security guarantees are implied.

## Development direction

Dedicated MeshCore companion firmware is the active development target. Preserve historical dual-boot releases without adding new features to them. Port the common input/decoder logic to FakeTec and Heltec V4 with separate hardware and screen adapters. Keep repeater/room firmware and deployment testing on a separate track.

## Build target

`aprsph_t114_companion` (PlatformIO); output `.pio/build/aprsph_t114_companion/firmware.uf2`. Review the full source tree and upstream license before pushing any public repository. Do not include credentials, device keys, exported settings, local build caches or private deployment configuration.
