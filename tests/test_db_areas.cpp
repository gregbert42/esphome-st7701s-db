// Host tests for components/st7701s_db/db_areas.h
#include <cassert>
#include <array>
#include <cstdio>
#include <vector>
#include "db_areas.h"

using namespace esphome::st7701s_db;

static bool same(const Rect &r, int x1, int y1, int x2, int y2) {
  return r.x1 == x1 && r.y1 == y1 && r.x2 == x2 && r.y2 == y2;
}

int main() {
  int n = 0;
  DirtyList d;
  assert(d.count() == 0); n++;
  // strips of one LVGL area (same x span, each starts on the row after the last) merge into one rect
  d.add({10, 0, 99, 19});
  d.add({10, 20, 99, 39});
  d.add({10, 40, 99, 45});
  assert(d.count() == 1); n++;
  assert(same(d[0], 10, 0, 99, 45)); n++;
  // a different area stays separate
  d.add({200, 5, 220, 9});
  assert(d.count() == 2); n++;
  assert(same(d[1], 200, 5, 220, 9)); n++;
  // same x span but not touching: separate
  d.add({200, 20, 220, 30});
  assert(d.count() == 3); n++;
  d.clear();
  assert(d.count() == 0); n++;
  // overflow: past MAX rects everything collapses into one bounding rect
  for (int i = 0; i < (int) DirtyList::MAX + 1; i++)
    d.add({i * 3, i * 10, i * 3 + 1, i * 10 + 2});
  assert(d.count() == 1); n++;
  assert(same(d[0], 0, 0, DirtyList::MAX * 3 + 1, DirtyList::MAX * 10 + 2)); n++;
  // and keeps growing as one rect after that
  d.add({500, 500, 510, 510});
  assert(d.count() == 1); n++;
  assert(same(d[0], 0, 0, 510, 510)); n++;
  // clear ends overflow mode: separate areas stay separate again
  d.clear();
  d.add({0, 0, 1, 1});
  d.add({50, 50, 51, 51});
  assert(d.count() == 2); n++;
  // uncovered(): the row segments of a rect that no covering rect will redraw
  {
    std::vector<std::array<int, 3>> got;
    auto emit = [&](int y, int x1, int x2) { got.push_back({y, x1, x2}); };
    Rect cov[] = {{20, 0, 39, 1}, {50, 1, 59, 5}};
    uncovered({10, 0, 69, 2}, cov, 2, emit);
    std::vector<std::array<int, 3>> want = {
        {0, 10, 19}, {0, 40, 69},                 // row 0: only the first cover
        {1, 10, 19}, {1, 40, 49}, {1, 60, 69},    // row 1: both
        {2, 10, 49}, {2, 60, 69},                 // row 2: only the second
    };
    assert(got == want); n++;
    got.clear();
    Rect all[] = {{0, 0, 479, 479}};
    uncovered({10, 10, 20, 20}, all, 1, emit);   // fully covered: nothing to copy
    assert(got.empty()); n++;
    uncovered({10, 10, 20, 11}, all, 0, emit);   // no covers: whole rows
    assert((got == std::vector<std::array<int, 3>>{{10, 10, 20}, {11, 10, 20}})); n++;
    got.clear();
    Rect overlap[] = {{30, 0, 60, 0}, {5, 0, 35, 0}};   // overlapping, out of order
    uncovered({0, 0, 99, 0}, overlap, 2, emit);
    assert((got == std::vector<std::array<int, 3>>{{0, 0, 4}, {0, 61, 99}})); n++;
  }
  std::printf("db_areas: %d checks passed\n", n);
}
