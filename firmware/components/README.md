# Patched components

`esp32_s3_touch_amoled_1_75` is the Waveshare board package 3.0.1 from the ESP Component Registry
with one change in `esp32_s3_touch_amoled_1_75.c`: LVGL draws in 20-line buffers instead of 50.
The buffers are in PSRAM, so every transfer to the display goes through an internal DMA buffer of
that size. With Wi-Fi on (sync mode) internal RAM has no free block for 50 lines (46 KB), and the
screen stopped drawing. 20 lines need about 18 KB. Sending straight from PSRAM
(`psram_dma_direct`) does not work with this panel, it shows a green screen.

`main/idf_component.yml` points the dependency here with `override_path`.
