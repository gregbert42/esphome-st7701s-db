// Pure timing helpers for the two-buffer driver (no ESP includes, host-testable).
#pragma once
#include <cstdint>

namespace esphome::st7701s_db {

// One panel refresh in ms, rounded up: (w + h porches) * (h + v porches) / pclk.
inline uint32_t frame_ms(uint32_t pclk_hz, uint16_t w, uint16_t h, uint16_t hpw, uint16_t hbp, uint16_t hfp,
                         uint16_t vpw, uint16_t vbp, uint16_t vfp) {
  uint64_t clocks = uint64_t(w + hpw + hbp + hfp) * uint64_t(h + vpw + vbp + vfp) * 1000;
  return uint32_t((clocks + pclk_hz - 1) / pclk_hz);
}

// How long to wait for a buffer switch before giving up: three refreshes plus slack.
inline uint32_t frame_timeout_ms(uint32_t pclk_hz, uint16_t w, uint16_t h, uint16_t hpw, uint16_t hbp, uint16_t hfp,
                                 uint16_t vpw, uint16_t vbp, uint16_t vfp) {
  return 3 * frame_ms(pclk_hz, w, h, hpw, hbp, hfp, vpw, vbp, vfp) + 10;
}

// The buffer to draw the next frame into: not the one on screen, not the one queued for it.
// -1 when there is none (two buffers with a switch still pending): wait for the switch.
inline int pick_back(int n_fbs, int queued, int shown) {
  for (int i = 1; i != n_fbs; i++) {
    int b = (queued + i) % n_fbs;
    if (b != shown)
      return b;
  }
  return -1;
}

// Even pacing. Refresh numbers count end-of-refresh interrupts; a frame handed to the panel during refresh v first
// appears in refresh v + 1.
// The refresh a frame started in refresh `start` should first appear in: `pace` refreshes later when it started on
// the beat (within a refresh of `next_start`), else as soon as it is ready (after a pause, or with pacing off).
inline uint32_t pace_target(uint32_t start, uint32_t next_start, uint8_t pace) {
  if (pace == 0 || start > next_start + 1)
    return start + 1;
  return start + pace;
}

// Hand a finished frame to the panel now? (during refresh `vsync`, for it to appear in refresh `target`)
inline bool present_due(uint32_t vsync, uint32_t target) { return vsync + 1 >= target; }

}  // namespace esphome::st7701s_db
