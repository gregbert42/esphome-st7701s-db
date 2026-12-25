// Host tests for components/st7701s_db/db_timing.h
#include <cassert>
#include <cstdio>
#include "db_timing.h"

using namespace esphome::st7701s_db;

int main() {
  int n = 0;
  // one refresh = (480+10+10+20) * (480+10+10+10) / pclk = 26.52 ms at 10 MHz, rounded up
  assert(frame_ms(10000000, 480, 480, 10, 10, 20, 10, 10, 10) == 27); n++;
  assert(frame_ms(12000000, 480, 480, 10, 10, 20, 10, 10, 10) == 23); n++;   // 22.1 ms
  // wait for the buffer switch: three refreshes plus slack
  assert(frame_timeout_ms(10000000, 480, 480, 10, 10, 20, 10, 10, 10) == 91); n++;
  // pick_back(): a buffer that is neither on screen nor queued for it; -1 = none free, wait for the switch
  assert(pick_back(2, 0, 0) == 1); n++;    // two buffers, nothing pending
  assert(pick_back(2, 1, 0) == -1); n++;   // two buffers, 1 queued while 0 shown: must wait
  assert(pick_back(3, 0, 0) == 1); n++;    // three buffers, nothing pending
  assert(pick_back(3, 1, 0) == 2); n++;    // three: the one neither shown nor queued
  assert(pick_back(3, 2, 1) == 0); n++;
  assert(pick_back(3, 0, 2) == 1); n++;
  // pace_target(): on the beat a frame appears `pace` refreshes after it started; after a pause, at once
  assert(pace_target(30, 30, 3) == 33); n++;   // started on the beat
  assert(pace_target(31, 30, 3) == 34); n++;   // started one refresh late: still a full pace
  assert(pace_target(40, 30, 3) == 41); n++;   // nothing drawn for a while: show as soon as ready
  assert(pace_target(5, 0, 3) == 6); n++;      // first frame
  assert(pace_target(30, 30, 0) == 31); n++;   // pacing off: as soon as possible
  // present_due(): hand the frame to the panel in the refresh before its slot (the switch happens at its end)
  assert(!present_due(31, 33)); n++;
  assert(present_due(32, 33)); n++;
  assert(present_due(35, 33)); n++;            // late: at once
  std::printf("db_timing: %d checks passed\n", n);
}
