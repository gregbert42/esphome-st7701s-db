#ifdef USE_ESP32_VARIANT_ESP32S3
#include "st7701s.h"
#include "db_timing.h"
#include "esp_timer.h"
#ifdef USE_LVGL
#include "lvgl_private.h"  // lv_display_t: the invalidated areas of the frame being drawn
#endif
#include "esphome/core/gpio.h"
#include "esphome/core/log.h"
#include <driver/gpio.h>

namespace esphome::st7701s_db {

void ST7701S::setup() {
  this->spi_setup();
  this->write_init_sequence_();

  esp_lcd_rgb_panel_config_t config{};
  config.flags.fb_in_psram = 1;
  config.bounce_buffer_size_px = this->width_ * 10;
  config.num_fbs = this->double_buffered_ ? this->n_fbs_ : 1;
  config.timings.h_res = this->width_;
  config.timings.v_res = this->height_;
  config.timings.hsync_pulse_width = this->hsync_pulse_width_;
  config.timings.hsync_back_porch = this->hsync_back_porch_;
  config.timings.hsync_front_porch = this->hsync_front_porch_;
  config.timings.vsync_pulse_width = this->vsync_pulse_width_;
  config.timings.vsync_back_porch = this->vsync_back_porch_;
  config.timings.vsync_front_porch = this->vsync_front_porch_;
  config.timings.flags.pclk_active_neg = this->pclk_inverted_;
  config.timings.pclk_hz = this->pclk_frequency_;
  config.clk_src = LCD_CLK_SRC_PLL160M;
  size_t data_pin_count = sizeof(this->data_pins_) / sizeof(this->data_pins_[0]);
  for (size_t i = 0; i != data_pin_count; i++) {
    config.data_gpio_nums[i] = static_cast<gpio_num_t>(this->data_pins_[i]->get_pin());
  }
  config.data_width = data_pin_count;
  config.disp_gpio_num = GPIO_NUM_NC;
  config.hsync_gpio_num = static_cast<gpio_num_t>(this->hsync_pin_->get_pin());
  config.vsync_gpio_num = static_cast<gpio_num_t>(this->vsync_pin_->get_pin());
  config.de_gpio_num = static_cast<gpio_num_t>(this->de_pin_->get_pin());
  config.pclk_gpio_num = static_cast<gpio_num_t>(this->pclk_pin_->get_pin());
  esp_err_t err = esp_lcd_new_rgb_panel(&config, &this->handle_);
  if (err != ESP_OK) {
    esph_log_e(TAG, "lcd_new_rgb_panel failed: %s", esp_err_to_name(err));
    this->mark_failed();
    return;
  }
  ESP_ERROR_CHECK(esp_lcd_panel_reset(this->handle_));
  ESP_ERROR_CHECK(esp_lcd_panel_init(this->handle_));
  if (this->double_buffered_) {
    if (this->n_fbs_ == 3)
      err = esp_lcd_rgb_panel_get_frame_buffer(this->handle_, 3, &this->fbs_[0], &this->fbs_[1], &this->fbs_[2]);
    else
      err = esp_lcd_rgb_panel_get_frame_buffer(this->handle_, 2, &this->fbs_[0], &this->fbs_[1]);
    if (err != ESP_OK) {
      esph_log_e(TAG, "get_frame_buffer failed: %s", esp_err_to_name(err));
      this->mark_failed();
      return;
    }
    size_t fb_bytes = this->width_ * this->height_ * 2;
    for (uint8_t i = 0; i != this->n_fbs_; i++)
      memset(this->fbs_[i], 0, fb_bytes);
    this->switch_sem_ = xSemaphoreCreateBinary();
    this->switch_timeout_ms_ = frame_timeout_ms(this->pclk_frequency_, this->width_, this->height_,
                                                this->hsync_pulse_width_, this->hsync_back_porch_,
                                                this->hsync_front_porch_, this->vsync_pulse_width_,
                                                this->vsync_back_porch_, this->vsync_front_porch_);
    esp_lcd_rgb_panel_event_callbacks_t cbs{};
    cbs.on_frame_buf_complete = on_frame_buf_complete_;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(this->handle_, &cbs, this));
  }
}

// End of a refresh: the bounce ISR has just picked up the queued buffer (if a new one was queued).
// It did that before this callback, outside switch_mux_. That is safe only because the ISR runs on the loop's core
// (setup() allocates it there, and ESPHome pins setup and loop to one core), so present_()'s critical section holds
// it off entirely. On the other core, present_() could slip in between, and shown_ would be one refresh early.
bool IRAM_ATTR ST7701S::on_frame_buf_complete_(esp_lcd_panel_handle_t panel,
                                               const esp_lcd_rgb_panel_event_data_t *edata, void *ctx) {
  auto *self = static_cast<ST7701S *>(ctx);
  BaseType_t woken = pdFALSE;
  portENTER_CRITICAL_ISR(&self->switch_mux_);
  self->vsync_ = self->vsync_ + 1;
  bool changed = self->shown_ != self->queued_;
  self->shown_ = self->queued_;
  portEXIT_CRITICAL_ISR(&self->switch_mux_);
  if (changed) {
    int n = self->shown_n_;
    if (n >= 0 && n < (int) (sizeof(self->shown_ms_) / sizeof(self->shown_ms_[0]))) {
      self->shown_ms_[n] = (uint32_t) (esp_timer_get_time() / 1000);
      self->shown_n_ = n + 1;
    }
    xSemaphoreGiveFromISR(self->switch_sem_, &woken);
  }
  return woken == pdTRUE;
}

// Copy one rect between a source with the given row stride and a full-screen frame buffer. No clipping: LVGL's areas
// stay inside its display, which has this panel's size (display.py refuses rotation and offsets).
void ST7701S::copy_rect_(uint8_t *dst, const uint8_t *src, const Rect &r, size_t src_stride) {
  const size_t fb_stride = this->width_ * 2;
  const size_t row_bytes = (r.x2 - r.x1 + 1) * 2;
  uint8_t *d = dst + r.y1 * fb_stride + r.x1 * 2;
  for (int y = r.y1; y <= r.y2; y++, d += fb_stride, src += src_stride)
    memcpy(d, src, row_bytes);
}

#ifdef USE_LVGL
// Once ESPHome's LVGL is set up, take over its flush: LVGL keeps drawing strips into its own (fast, internal)
// buffer, and we copy them into a hidden frame buffer.
void ST7701S::hook_lvgl_() {
  lv_display_t *disp = lv_display_get_default();
  if (disp == nullptr || lv_display_get_buf_active(disp) == nullptr)
    return;  // LVGL not set up yet
  lv_display_set_flush_cb(disp, flush_cb_);
  lv_display_set_user_data(disp, this);  // was ESPHome's LvglComponent; only its flush callback, replaced above, read it
  lv_obj_invalidate(lv_screen_active());
  this->refr_timer_ = lv_display_get_refr_timer(disp);
  this->set_frame_pace(this->pace_);
  this->lvgl_hooked_ = true;
  ESP_LOGI(TAG, "LVGL flushing into %u frame buffers (switch timeout %u ms)", this->n_fbs_,
           (unsigned) this->switch_timeout_ms_);
}

// First strip of a frame: pick a free buffer (waiting for the panel to switch if there is none), then bring it up
// to the latest frame by copying what it's missing from the last queued buffer, except where this frame is about
// to redraw anyway (LVGL's invalidated areas).
void ST7701S::begin_frame_(lv_display_t *disp) {
  uint32_t start = millis();
  int back;
  for (;;) {
    portENTER_CRITICAL(&this->switch_mux_);
    back = pick_back(this->n_fbs_, this->queued_, this->shown_);
    portEXIT_CRITICAL(&this->switch_mux_);
    if (back >= 0)
      break;
    uint32_t waited = millis() - start;
    if (waited >= this->switch_timeout_ms_ ||
        xSemaphoreTake(this->switch_sem_, pdMS_TO_TICKS(this->switch_timeout_ms_ - waited)) != pdTRUE) {
      this->timeouts_++;
      uint32_t now = millis();
      if (this->timeouts_ == 1 || now - this->timeout_logged_ >= 60000) {
        ESP_LOGW(TAG, "frame buffer switch timed out after %u ms (%u since boot)", (unsigned) this->switch_timeout_ms_,
                 (unsigned) this->timeouts_);
        this->timeout_logged_ = now;
      }
      back = (this->queued_ + 1) % this->n_fbs_;  // the panel isn't switching: draw anyway
      break;
    }
  }
  this->last_wait_ms_ = millis() - start;
  this->back_ = back;
  if (!this->requested_)  // not started by pace_loop_(): it started now
    this->start_vs_ = this->vsync_;
  this->requested_ = false;
  this->target_ = pace_target(this->start_vs_, this->next_start_, this->pace_);

  auto *dst = static_cast<uint8_t *>(this->fbs_[back]);
  const auto *src = static_cast<const uint8_t *>(this->fbs_[this->queued_]);
  const size_t fb_stride = this->width_ * 2;
  Rect cov[LV_INV_BUF_SIZE];
  size_t ncov = 0;
  for (uint32_t i = 0; i != disp->inv_p; i++) {
    if (disp->inv_area_joined[i] == 0) {
      const lv_area_t &a = disp->inv_areas[i];
      cov[ncov++] = Rect{(int) a.x1, (int) a.y1, (int) a.x2, (int) a.y2};
    }
  }
  DirtyList &stale = this->stale_[back];
  int64_t t_stale = esp_timer_get_time();
  for (size_t i = 0; i != stale.count(); i++) {
    uncovered(stale[i], cov, ncov, [&](int y, int x1, int x2) {
      size_t off = y * fb_stride + x1 * 2;
      memcpy(dst + off, src + off, (x2 - x1 + 1) * 2);
    });
  }
  stale.clear();
  this->prof_stale_us += (uint32_t) (esp_timer_get_time() - t_stale);
  this->prof_frames++;
  this->drawn_.clear();
  this->frame_open_ = true;
}

// Every refresh number we let LVGL start a frame (when there is anything to draw), first bringing the animations
// to that moment, so each frame shows them exactly `pace` refreshes after the one before.
void ST7701S::pace_loop_() {
  if (this->pending_ && present_due(this->vsync_, this->target_))
    this->present_();
  bool anim = lv_anim_count_running() > 0;
  if (!this->pending_ && !this->frame_open_ && this->vsync_ >= this->next_start_) {
    if (anim)
      lv_anim_refr_now();
    lv_display_t *disp = lv_display_get_default();
    if (disp->inv_p > 0 && !this->requested_) {
      lv_timer_ready(this->refr_timer_);
      this->requested_ = true;  // the frame starts now (its first strip arrives once LVGL has drawn it)
      this->start_vs_ = this->vsync_;
    }
  }
  bool fast = this->pending_ || anim;  // poll every pass while timing matters, not every 16 ms
  if (fast != this->fast_) {
    this->fast_ = fast;
    if (fast)
      this->fast_loop_.start();
    else
      this->fast_loop_.stop();
  }
}

void ST7701S::flush_cb_(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
  auto *self = static_cast<ST7701S *>(lv_display_get_user_data(disp));
  if (!self->frame_open_)
    self->begin_frame_(disp);
  Rect r{(int) area->x1, (int) area->y1, (int) area->x2, (int) area->y2};
  int64_t t_copy = esp_timer_get_time();
  self->copy_rect_(static_cast<uint8_t *>(self->fbs_[self->back_]), px_map, r,
                   lv_draw_buf_width_to_stride(r.x2 - r.x1 + 1, LV_COLOR_FORMAT_RGB565));
  self->prof_flush_us += (uint32_t) (esp_timer_get_time() - t_copy);
  self->prof_flushes++;
  self->drawn_.add(r);
  if (lv_display_flush_is_last(disp)) {
    // the other buffers now lack what this frame drew
    for (uint8_t b = 0; b != self->n_fbs_; b++) {
      if (b == self->back_)
        continue;
      for (size_t i = 0; i != self->drawn_.count(); i++)
        self->stale_[b].add(self->drawn_[i]);
    }
    self->frame_open_ = false;
    // paced: hold it until the refresh before its slot (loop() hands it over); else queue it now
    if (present_due(self->vsync_, self->target_))
      self->present_();
    else
      self->pending_ = true;
  }
  lv_display_flush_ready(disp);
}
#endif

void ST7701S::set_frame_pace(uint8_t n) {
  this->pace_ = n;
  // paced: only pace_loop_() starts LVGL's refresh (ESPHome's own default period is 16 ms)
#ifdef USE_LVGL
  if (this->refr_timer_ != nullptr)
    lv_timer_set_period(this->refr_timer_, n ? 5 * 60 * 1000 : 16);
#endif
  if (n == 0 && this->pending_)
    this->present_();
}

// Queue the finished frame; the panel switches to it at the end of the current refresh.
// draw_bitmap is fine inside the critical section: given one of the panel's own buffers, with bounce buffers on
// (setup() always sets them), it only stores the buffer's index (ESP-IDF 5.5.6). Without them it would sync the cache.
void ST7701S::present_() {
  portENTER_CRITICAL(&this->switch_mux_);
  this->queued_ = this->back_;
  esp_lcd_panel_draw_bitmap(this->handle_, 0, 0, this->width_, this->height_,
                            static_cast<const uint8_t *>(this->fbs_[this->back_]));
  uint32_t shows_in = this->vsync_ + 1;
  portEXIT_CRITICAL(&this->switch_mux_);
  if (this->pace_ && shows_in > this->target_)
    this->late_++;
  this->next_start_ = shows_in;
  this->pending_ = false;
}

void ST7701S::loop() {
  if (this->handle_ == nullptr)
    return;
  if (!this->double_buffered_) {
    esp_lcd_rgb_panel_restart(this->handle_);
    return;
  }
#ifdef USE_LVGL
  if (!this->lvgl_hooked_)
    this->hook_lvgl_();
  else if (this->pace_)
    this->pace_loop_();
#endif
}

void ST7701S::draw_pixels_at(int x_start, int y_start, int w, int h, const uint8_t *ptr, display::ColorOrder order,
                             display::ColorBitness bitness, bool big_endian, int x_offset, int y_offset, int x_pad) {
  if (w <= 0 || h <= 0)
    return;
  // if color mapping is required, pass the buck.
  // note that endianness is not considered here - it is assumed to match!
  if (bitness != display::COLOR_BITNESS_565) {
    display::Display::draw_pixels_at(x_start, y_start, w, h, ptr, order, bitness, big_endian, x_offset, y_offset,
                                     x_pad);
    return;
  }
  x_start += this->offset_x_;
  y_start += this->offset_y_;
  esp_err_t err;
  // x_ and y_offset are offsets into the source buffer, unrelated to our own offsets into the display.
  if (x_offset == 0 && x_pad == 0 && y_offset == 0) {
    // we could deal here with a non-zero y_offset, but if x_offset is zero, y_offset probably will be so don't bother
    err = esp_lcd_panel_draw_bitmap(this->handle_, x_start, y_start, x_start + w, y_start + h, ptr);
  } else {
    // draw line by line
    auto stride = x_offset + w + x_pad;
    for (int y = 0; y != h; y++) {
      err = esp_lcd_panel_draw_bitmap(this->handle_, x_start, y + y_start, x_start + w, y + y_start + 1,
                                      ptr + ((y + y_offset) * stride + x_offset) * 2);
      if (err != ESP_OK)
        break;
    }
  }
  if (err != ESP_OK) {
    esph_log_e(TAG, "lcd_lcd_panel_draw_bitmap failed: %s", esp_err_to_name(err));
  }
}

void ST7701S::draw_pixel_at(int x, int y, Color color) {
  if (this->is_point_clipped(x, y))
    return;  // NOLINT

  switch (this->rotation_) {
    case display::DISPLAY_ROTATION_0_DEGREES:
      break;
    case display::DISPLAY_ROTATION_90_DEGREES:
      std::swap(x, y);
      x = this->width_ - x - 1;
      break;
    case display::DISPLAY_ROTATION_180_DEGREES:
      x = this->width_ - x - 1;
      y = this->height_ - y - 1;
      break;
    case display::DISPLAY_ROTATION_270_DEGREES:
      std::swap(x, y);
      y = this->height_ - y - 1;
      break;
  }
  auto pixel = convert_big_endian(display::ColorUtil::color_to_565(color));

  this->draw_pixels_at(x, y, 1, 1, (const uint8_t *) &pixel, display::COLOR_ORDER_RGB, display::COLOR_BITNESS_565, true,
                       0, 0, 0);
  this->feed_wdt_per_pixel_();
}

void ST7701S::write_command_(uint8_t value) {
  this->enable();
  if (this->dc_pin_ == nullptr) {
    this->write(value, 9);
  } else {
    this->dc_pin_->digital_write(false);
    this->write_byte(value);
    this->dc_pin_->digital_write(true);
  }
  this->disable();
}

void ST7701S::write_data_(uint8_t value) {
  this->enable();
  if (this->dc_pin_ == nullptr) {
    this->write(value | 0x100, 9);
  } else {
    this->dc_pin_->digital_write(true);
    this->write_byte(value);
  }
  this->disable();
}

/**
 * this relies upon the init sequence being well-formed, which is guaranteed by the Python init code.
 */

void ST7701S::write_sequence_(uint8_t cmd, size_t len, const uint8_t *bytes) {
  this->write_command_(cmd);
  while (len-- != 0)
    this->write_data_(*bytes++);
}

void ST7701S::write_init_sequence_() {
  for (size_t i = 0; i != this->init_sequence_.size();) {
    uint8_t cmd = this->init_sequence_[i++];
    size_t len = this->init_sequence_[i++];
    if (len == ST7701S_DELAY_FLAG) {
      ESP_LOGV(TAG, "Delay %dms", cmd);
      delay(cmd);
    } else {
      this->write_sequence_(cmd, len, &this->init_sequence_[i]);
      i += len;
      ESP_LOGV(TAG, "Command %X, %d bytes", cmd, len);
      if (cmd == SW_RESET_CMD)
        delay(6);
    }
  }
  // st7701 does not appear to support axis swapping
  this->write_sequence_(CMD2_BKSEL, sizeof(CMD2_BK0), CMD2_BK0);
  this->write_command_(SDIR_CMD);  // this is in the BK0 command set
  this->write_data_(this->mirror_x_ ? 0x04 : 0x00);
  uint8_t val = this->color_mode_ == display::COLOR_ORDER_BGR ? 0x08 : 0x00;
  if (this->mirror_y_)
    val |= 0x10;
  this->write_command_(MADCTL_CMD);
  this->write_data_(val);
  ESP_LOGD(TAG, "write MADCTL %X", val);
  this->write_command_(this->invert_colors_ ? INVERT_ON : INVERT_OFF);
  // can't avoid this inline delay due to the need to complete setup before anything else tries to draw.
  delay(120);  // NOLINT
  this->write_command_(SLEEP_OUT);
  this->write_command_(DISPLAY_ON);
  this->spi_teardown();  // SPI not needed after this
  delay(10);
}

void ST7701S::dump_config() {
  ESP_LOGCONFIG("", "ST7701S RGB LCD");
  ESP_LOGCONFIG(TAG,
                "  Height: %u\n"
                "  Width: %u",
                this->height_, this->width_);
  LOG_PIN("  CS Pin: ", this->cs_);
  LOG_PIN("  DC Pin: ", this->dc_pin_);
  LOG_PIN("  DE Pin: ", this->de_pin_);
  LOG_PIN("  Reset Pin: ", this->reset_pin_);
  size_t data_pin_count = sizeof(this->data_pins_) / sizeof(this->data_pins_[0]);
  char pin_summary[GPIO_SUMMARY_MAX_LEN];
  for (size_t i = 0; i != data_pin_count; i++) {
    this->data_pins_[i]->dump_summary(pin_summary, sizeof(pin_summary));
    ESP_LOGCONFIG(TAG, "  Data pin %d: %s", i, pin_summary);
  }
  ESP_LOGCONFIG(TAG, "  SPI Data rate: %dMHz", (unsigned) (this->data_rate_ / 1000000));
}

}  // namespace esphome::st7701s_db
#endif  // USE_ESP32_VARIANT_ESP32S3
