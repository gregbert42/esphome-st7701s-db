//
// Created by Clyde Stubbs on 29/10/2023.
//
#pragma once

// only applicable on ESP32-S3
#ifdef USE_ESP32_VARIANT_ESP32S3
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/spi/spi.h"
#include "esphome/components/display/display.h"
#include "esp_lcd_panel_ops.h"

#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "db_areas.h"
#ifdef USE_LVGL
#include "lvgl.h"
#endif

namespace esphome::st7701s_db {

constexpr static const char *const TAG = "display.st7701s_db";
const uint8_t SW_RESET_CMD = 0x01;
const uint8_t SLEEP_OUT = 0x11;
const uint8_t SDIR_CMD = 0xC7;
const uint8_t MADCTL_CMD = 0x36;
const uint8_t INVERT_OFF = 0x20;
const uint8_t INVERT_ON = 0x21;
const uint8_t DISPLAY_ON = 0x29;
const uint8_t CMD2_BKSEL = 0xFF;
const uint8_t CMD2_BK0[5] = {0x77, 0x01, 0x00, 0x00, 0x10};
const uint8_t ST7701S_DELAY_FLAG = 0xFF;

class ST7701S final : public display::Display,
                      public spi::SPIDevice<spi::BIT_ORDER_MSB_FIRST, spi::CLOCK_POLARITY_LOW, spi::CLOCK_PHASE_LEADING,
                                            spi::DATA_RATE_1MHZ> {
 public:
  void update() override { this->do_update_(); }
  void setup() override;
  void loop() override;
  void draw_pixels_at(int x_start, int y_start, int w, int h, const uint8_t *ptr, display::ColorOrder order,
                      display::ColorBitness bitness, bool big_endian, int x_offset, int y_offset, int x_pad) override;

  display::ColorOrder get_color_mode() { return this->color_mode_; }
  void set_color_mode(display::ColorOrder color_mode) { this->color_mode_ = color_mode; }
  void set_invert_colors(bool invert_colors) { this->invert_colors_ = invert_colors; }

  void add_data_pin(InternalGPIOPin *data_pin, size_t index) { this->data_pins_[index] = data_pin; };
  void set_de_pin(InternalGPIOPin *de_pin) { this->de_pin_ = de_pin; }
  void set_pclk_pin(InternalGPIOPin *pclk_pin) { this->pclk_pin_ = pclk_pin; }
  void set_vsync_pin(InternalGPIOPin *vsync_pin) { this->vsync_pin_ = vsync_pin; }
  void set_hsync_pin(InternalGPIOPin *hsync_pin) { this->hsync_pin_ = hsync_pin; }
  void set_dc_pin(GPIOPin *dc_pin) { this->dc_pin_ = dc_pin; }
  void set_reset_pin(GPIOPin *reset_pin) { this->reset_pin_ = reset_pin; }
  void set_width(uint16_t width) { this->width_ = width; }
  void set_pclk_frequency(uint32_t pclk_frequency) { this->pclk_frequency_ = pclk_frequency; }
  void set_pclk_inverted(bool inverted) { this->pclk_inverted_ = inverted; }
  void set_double_buffered(bool on) { this->double_buffered_ = on; }
  void set_frame_buffers(uint8_t n) { this->n_fbs_ = n; }
  // Even pacing: start a frame every `n` refreshes and show it exactly `n` refreshes after it started (0 = draw and
  // show as soon as possible).
  void set_frame_pace(uint8_t n);
  uint8_t frame_pace() const { return this->pace_; }
  uint32_t late_frames() const { return this->late_; }  // DEV: paced frames that missed their slot
  uint32_t last_wait_ms() const { return this->last_wait_ms_; }  // DEV: time the last frame waited for a free buffer
  // DEV: summed since the last prof_take(): us in flush copies, us in the stale-area copy, flushes, frames
  uint32_t prof_flush_us{0}, prof_stale_us{0}, prof_flushes{0}, prof_frames{0};
  // DEV: record when frames reach the screen
  void shown_arm() { this->shown_n_ = 0; }
  int shown_stop() {
    int n = this->shown_n_;
    this->shown_n_ = -1;
    return n;
  }
  uint32_t shown_ms(int i) const { return this->shown_ms_[i]; }
  // DEV: the frame buffer on screen (two-buffer mode), native RGB565
  const uint16_t *shown_fb() const { return static_cast<const uint16_t *>(this->fbs_[this->shown_]); }
  void set_dimensions(uint16_t width, uint16_t height) {
    this->width_ = width;
    this->height_ = height;
  }
  int get_width() override { return this->width_; }
  int get_height() override { return this->height_; }
  void set_hsync_back_porch(uint16_t hsync_back_porch) { this->hsync_back_porch_ = hsync_back_porch; }
  void set_hsync_front_porch(uint16_t hsync_front_porch) { this->hsync_front_porch_ = hsync_front_porch; }
  void set_hsync_pulse_width(uint16_t hsync_pulse_width) { this->hsync_pulse_width_ = hsync_pulse_width; }
  void set_vsync_pulse_width(uint16_t vsync_pulse_width) { this->vsync_pulse_width_ = vsync_pulse_width; }
  void set_vsync_back_porch(uint16_t vsync_back_porch) { this->vsync_back_porch_ = vsync_back_porch; }
  void set_vsync_front_porch(uint16_t vsync_front_porch) { this->vsync_front_porch_ = vsync_front_porch; }
  void set_init_sequence(const std::vector<uint8_t> &init_sequence) { this->init_sequence_ = init_sequence; }
  void set_mirror_x(bool mirror_x) { this->mirror_x_ = mirror_x; }
  void set_mirror_y(bool mirror_y) { this->mirror_y_ = mirror_y; }
  void set_offsets(int16_t offset_x, int16_t offset_y) {
    this->offset_x_ = offset_x;
    this->offset_y_ = offset_y;
  }
  display::DisplayType get_display_type() override { return display::DisplayType::DISPLAY_TYPE_COLOR; }
  int get_width_internal() override { return this->width_; }
  int get_height_internal() override { return this->height_; }
  void dump_config() override;
  void draw_pixel_at(int x, int y, Color color) override;

  // this will be horribly slow.
 protected:
  void write_command_(uint8_t value);
  void write_data_(uint8_t value);
  void write_sequence_(uint8_t cmd, size_t len, const uint8_t *bytes);
  void write_init_sequence_();

  InternalGPIOPin *de_pin_{nullptr};
  InternalGPIOPin *pclk_pin_{nullptr};
  InternalGPIOPin *hsync_pin_{nullptr};
  InternalGPIOPin *vsync_pin_{nullptr};
  GPIOPin *reset_pin_{nullptr};
  GPIOPin *dc_pin_{nullptr};
  InternalGPIOPin *data_pins_[16] = {};
  uint16_t hsync_pulse_width_ = 10;
  uint16_t hsync_back_porch_ = 10;
  uint16_t hsync_front_porch_ = 20;
  uint16_t vsync_pulse_width_ = 10;
  uint16_t vsync_back_porch_ = 10;
  uint16_t vsync_front_porch_ = 10;
  std::vector<uint8_t> init_sequence_;
  uint32_t pclk_frequency_ = 16 * 1000 * 1000;
  bool pclk_inverted_{true};

  bool invert_colors_{};
  display::ColorOrder color_mode_{display::COLOR_ORDER_BGR};
  size_t width_{};
  size_t height_{};
  int16_t offset_x_{0};
  int16_t offset_y_{0};
  bool mirror_x_{};
  bool mirror_y_{};

  esp_lcd_panel_handle_t handle_{};

  // Two or three frame buffers: LVGL draws strips into its own buffer, the flush copies them into a buffer that is
  // neither on screen nor queued, and queues it; the panel switches at the end of a refresh.
  bool double_buffered_{false};
  uint8_t n_fbs_{2};
  void *fbs_[3]{};
  DirtyList stale_[3];          // per buffer: what later frames drew that it doesn't have yet
  volatile uint8_t queued_{0};  // last buffer handed to the panel
  volatile uint8_t shown_{0};   // buffer on screen (set by the end-of-refresh interrupt)
  SemaphoreHandle_t switch_sem_{};
  portMUX_TYPE switch_mux_ = portMUX_INITIALIZER_UNLOCKED;
  uint32_t switch_timeout_ms_{100};
  bool lvgl_hooked_{false};
  uint32_t timeouts_{0};        // buffer switches that never came, since boot
  uint32_t timeout_logged_{0};  // millis() of the last log line about them
  uint32_t last_wait_ms_{0};
  uint8_t back_{1};         // buffer the current frame draws into
  bool frame_open_{false};  // a frame's first strip has arrived
  DirtyList drawn_;         // what this frame drew
  // Even pacing (frame_pace). Refresh numbers count end-of-refresh interrupts.
  volatile uint32_t vsync_{0};  // refreshes completed
  uint8_t pace_{0};
  uint32_t start_vs_{0};      // refresh number when the current frame was started
  uint32_t target_{0};        // refresh number the finished frame should first appear in
  uint32_t next_start_{0};    // earliest refresh number for the next frame to start
  bool pending_{false};       // a finished frame is waiting for its slot
  bool requested_{false};     // we asked LVGL to draw a frame
  uint32_t late_{0};
  HighFrequencyLoopRequester fast_loop_;
  bool fast_{false};
  void present_();
#ifdef USE_LVGL
  lv_timer_t *refr_timer_{nullptr};
  void pace_loop_();
#endif
  // DEV: when each new buffer reached the screen
  uint32_t shown_ms_[200]{};
  volatile int shown_n_{-1};
  static bool on_frame_buf_complete_(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *edata,
                                     void *ctx);
  void copy_rect_(uint8_t *dst, const uint8_t *src, const Rect &r, size_t src_stride);
#ifdef USE_LVGL
  void begin_frame_(lv_display_t *disp);
  void hook_lvgl_();
  static void flush_cb_(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map);
#endif
};

}  // namespace esphome::st7701s_db
#endif
