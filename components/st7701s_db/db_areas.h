// The rectangles drawn in one frame, so the next frame can copy them into the other buffer
// (pure, no ESP includes, host-testable).
#pragma once
#include <cstddef>

namespace esphome::st7701s_db {

struct Rect {
  int x1, y1, x2, y2;  // inclusive, like lv_area_t
};

class DirtyList {
 public:
  static constexpr size_t MAX = 40;  // LVGL keeps at most 32 areas a frame

  void clear() {
    this->n_ = 0;
    this->overflow_ = false;
  }
  size_t count() const { return this->n_; }
  const Rect &operator[](size_t i) const { return this->r_[i]; }

  // Strips of one LVGL area arrive top to bottom with the same x span: grow the last rect instead of adding.
  void add(const Rect &a) {
    if (this->n_ != 0) {
      Rect &last = this->r_[this->n_ - 1];
      if (this->overflow_ || (last.x1 == a.x1 && last.x2 == a.x2 && last.y2 + 1 == a.y1)) {
        if (a.x1 < last.x1) last.x1 = a.x1;
        if (a.y1 < last.y1) last.y1 = a.y1;
        if (a.x2 > last.x2) last.x2 = a.x2;
        if (a.y2 > last.y2) last.y2 = a.y2;
        return;
      }
    }
    if (this->n_ == MAX) {  // too many: one bounding rect from now on
      Rect u = this->r_[0];
      for (size_t i = 1; i != this->n_; i++) {
        const Rect &r = this->r_[i];
        if (r.x1 < u.x1) u.x1 = r.x1;
        if (r.y1 < u.y1) u.y1 = r.y1;
        if (r.x2 > u.x2) u.x2 = r.x2;
        if (r.y2 > u.y2) u.y2 = r.y2;
      }
      this->r_[0] = u;
      this->n_ = 1;
      this->overflow_ = true;
      this->add(a);
      return;
    }
    this->r_[this->n_++] = a;
  }

 private:
  Rect r_[MAX]{};
  size_t n_{0};
  bool overflow_{false};
};

// Call emit(y, x1, x2) for each row segment of r that none of the n covering rects contains.
// n is small (LVGL's invalidated areas, at most 32).
template<typename F> void uncovered(const Rect &r, const Rect *cov, size_t n, F emit) {
  for (int y = r.y1; y <= r.y2; y++) {
    int x = r.x1;  // first column not yet emitted or covered
    while (x <= r.x2) {
      // the cover that contains x and reaches furthest right, else the nearest one starting after x
      int reach = -1, next = r.x2 + 1;
      for (size_t i = 0; i != n; i++) {
        const Rect &c = cov[i];
        if (y < c.y1 || y > c.y2 || c.x2 < x)
          continue;
        if (c.x1 <= x) {
          if (c.x2 > reach) reach = c.x2;
        } else if (c.x1 < next) {
          next = c.x1;
        }
      }
      if (reach >= x) {
        x = reach + 1;  // skip the covered run
      } else {
        emit(y, x, next - 1);
        x = next;
      }
    }
  }
}

}  // namespace esphome::st7701s_db
