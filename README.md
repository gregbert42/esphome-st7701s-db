# st7701s_db: ESPHome ST7701S display driver with two frame buffers

ESPHome's `st7701s` display driver (from 2026.10.2) with one addition: `double_buffered: true`. LVGL animations
stop tearing, because the panel only ever shows finished frames.

For ESP32-S3 boards with an ST7701S panel on the 16-bit RGB interface, PSRAM, and LVGL.

Background: [esphome/feature-requests discussion 3845](https://github.com/esphome/feature-requests/discussions/3845).

## Use it

Add this to your YAML file:

```yaml
external_components:
  - source: github://gregbert42/esphome-st7701s-db
    components: [st7701s_db]

display:
  - platform: st7701s_db
    double_buffered: true
    # everything else as for the st7701s platform

lvgl:
  buffer_size: 12%
```

[example.yaml](example.yaml) is a complete configuration for the Waveshare ESP32-S3-Touch-LCD-2.8C: a bar sweeping
across the screen and a spinner. On that board (ESPHome 2026.10.2) it does not tear with `double_buffered: true`, and it
does with `false`.

The example uses the `components` folder next to it. To do the same, copy that folder next to your YAML file and use
`source: {type: local, path: components}`.

If you use `st7701s` now, change the platform name and add `double_buffered: true`.

If you use `mipi_rgb` now, the options are different:

- Give the panel's `init_sequence` yourself. There are no board models here.
- There is no `pixel_mode`. Set it in the init sequence (`[0x3A, 0x66]` is 18 bit).
- If red and blue come out swapped, swap the `red` and `blue` pin lists.

## Options added to st7701s

| Option | Default | What it does |
|---|---|---|
| `double_buffered` | `false` | Use two frame buffers and switch between them at the end of a refresh |
| `frame_buffers` | `2` | `3` was no faster here and takes another 460 KB of PSRAM at 480x480 |
| `frame_pace` | `0` | Show a new frame every N refreshes, for even steps. `0` shows each one as soon as it is ready |

## How it works

LVGL keeps drawing strips into its own small buffer in internal RAM. The driver copies each strip into the frame
buffer that is not on screen, and queues that buffer after the last strip. The panel switches at the end of the
refresh.

The driver does not wait for the switch at the end of a frame. It waits when the next frame's first strip is ready, and
by then the switch has usually happened. Before that strip it copies over what the hidden buffer is missing, except
the areas LVGL is about to redraw.

Letting LVGL draw straight into the frame buffers (direct mode) was slower, because they are in PSRAM.

## Measurements

480x480, 10 MHz pixel clock, LVGL drawing on both cores, rotating 48x230 images. Average time between frames:

| Driver | 1 image | 4 images | Tearing |
|---|---|---|---|
| `st7701s`, one buffer | 50 ms | 80 ms | yes |
| This one, LVGL direct mode (not included) | 83 ms | 122 ms | |
| This one | 49 ms | 81 ms | no |

So it removes the tearing at about the same speed. The other settings in the example (`execute_from_psram`, the
caches, `-O2`, both cores, the loop interval) are what make drawing itself faster.

## Limits

- Tested on one board only, the Waveshare ESP32-S3-Touch-LCD-2.8C, with ESPHome 2026.10.2.
- It uses LVGL internals, so a later ESPHome or LVGL version may break it.
- `double_buffered` needs one LVGL instance on this display only, without LVGL `rotation` or display offsets. Other
  setups are refused when the configuration is checked.
- It takes over the LVGL display's flush callback and user data.
- With `double_buffered` on, it does not restart the panel on every loop as `st7701s` does. The picture has not shifted
  on my board, but tell me if it does on yours.

## Tests

`bash tests/run.sh` tests the timing and area helpers on a computer, with no board.

## Credits and license

The driver is ESPHome's `st7701s` by Clyde Stubbs ([@clydebarrow](https://github.com/clydebarrow)) and the ESPHome
contributors, with changes. It keeps ESPHome's license: GPLv3 for the C++ files, MIT for the rest. See [LICENSE](LICENSE).

The panel setup in the example comes from
[agillis/esphome-modular-lvgl-buttons](https://github.com/agillis/esphome-modular-lvgl-buttons) (MIT).
