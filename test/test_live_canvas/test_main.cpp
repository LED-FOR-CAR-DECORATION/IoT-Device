#include <Arduino.h>
#include <unity.h>
#include <algorithm>
#include "LiveFrameAssembler.h"
#include "core/FactoryResetButton.h"
#include "effects/EffectManager.h"
#include "utils/ColorUtils.h"

struct LiveCanvasTestProbe {
    static uint16_t pixel(CustomProjectionEffect& canvas, int x, int y) { return canvas.pixelBuffer[y * 64 + x]; }
    static bool dirty(CustomProjectionEffect& canvas) { return canvas.needsRedraw; }
};

void test_repeated_mode_selection_preserves_previous_strokes() {
    auto& effects = EffectManager::getInstance();
    auto& canvas = effects.getCustomEffect();
    TEST_ASSERT_TRUE(canvas.resetToBlankCanvas());
    const uint8_t red[] = {1,1,255,0,0};
    const uint8_t blue[] = {2,2,0,0,255};
    TEST_ASSERT_TRUE(canvas.drawLiveBatch(red,1));
    effects.setMode(EffectMode::CUSTOM_PRESET);
    TEST_ASSERT_TRUE(canvas.drawLiveBatch(blue,1));
    effects.setMode(EffectMode::CUSTOM_PRESET);
    TEST_ASSERT_EQUAL_HEX16(0xf800,LiveCanvasTestProbe::pixel(canvas,1,1));
    TEST_ASSERT_EQUAL_HEX16(0x001f,LiveCanvasTestProbe::pixel(canvas,2,2));
}

void test_batches_invalidate_renderer_and_reject_invalid_batch_atomically() {
    auto& canvas = EffectManager::getInstance().getCustomEffect();
    TEST_ASSERT_TRUE(canvas.resetToBlankCanvas());
    DeviceSettings settings;
    canvas.update(settings);
    TEST_ASSERT_FALSE(LiveCanvasTestProbe::dirty(canvas));
    const uint8_t green[] = {3,3,0,255,0};
    TEST_ASSERT_TRUE(canvas.drawLiveBatch(green,1));
    TEST_ASSERT_TRUE(LiveCanvasTestProbe::dirty(canvas));
    const uint8_t invalid[] = {4,4,255,255,255,64,4,255,0,0};
    TEST_ASSERT_FALSE(canvas.drawLiveBatch(invalid,2));
    TEST_ASSERT_EQUAL_HEX16(0,LiveCanvasTestProbe::pixel(canvas,4,4));
    TEST_ASSERT_EQUAL_HEX16(0x07e0,LiveCanvasTestProbe::pixel(canvas,3,3));
}

void test_factory_reset_requires_continuous_five_second_hold() {
    FactoryResetButton button;
    TEST_ASSERT_FALSE(button.update(false, 0));
    TEST_ASSERT_FALSE(button.update(true, 100));
    TEST_ASSERT_FALSE(button.update(true, 130));
    TEST_ASSERT_FALSE(button.update(true, 5129));
    TEST_ASSERT_TRUE(button.update(true, 5130));
    TEST_ASSERT_FALSE(button.update(true, 9000));
}

void test_factory_reset_short_press_release_and_bounce_cancel_hold() {
    FactoryResetButton button;
    button.update(false, 0);
    button.update(true, 100);
    TEST_ASSERT_FALSE(button.update(false, 110));
    TEST_ASSERT_FALSE(button.update(false, 6000));
    button.update(true, 6100);
    button.update(true, 6130);
    TEST_ASSERT_FALSE(button.update(false, 10000));
    button.update(false, 10030);
    button.update(true, 11000);
    button.update(true, 11030);
    TEST_ASSERT_FALSE(button.update(true, 16029));
    TEST_ASSERT_TRUE(button.update(true, 16030));
}

void test_factory_reset_survives_millis_wrap_and_requires_release_after_reboot() {
    FactoryResetButton button;
    TEST_ASSERT_FALSE(button.update(true, 0));
    TEST_ASSERT_FALSE(button.update(true, 30));
    TEST_ASSERT_FALSE(button.update(true, 6000));
    button.update(false, 6100);
    button.update(false, 6130);
    button.update(true, UINT32_MAX - 100);
    button.update(true, UINT32_MAX - 70);
    TEST_ASSERT_FALSE(button.update(true, 4928));
    TEST_ASSERT_TRUE(button.update(true, 4929));
}

// Builds one 0x1B chunk into out; returns its length.
static size_t buildLiveFrameChunk(uint8_t* out, uint16_t seq, uint16_t offset, const uint8_t* data, uint8_t len) {
    out[0] = 0xAA; out[1] = 0x1B; out[2] = seq >> 8; out[3] = seq & 0xff;
    out[4] = offset >> 8; out[5] = offset & 0xff; out[6] = len;
    memcpy(out + 7, data, len);
    uint8_t checksum = 0;
    for (size_t i = 1; i < 7u + len; ++i) checksum ^= out[i];
    out[7 + len] = checksum; out[8 + len] = 0x55;
    return 9u + len;
}

static uint8_t liveFrameSource[LiveFrameAssembler::kFrameBytes];

static LiveFrameAssembler::Result feedLiveFrame(LiveFrameAssembler& assembler, uint16_t seq, uint8_t chunkSize) {
    uint8_t chunk[LiveFrameAssembler::kMaxChunkData + LiveFrameAssembler::kOverheadBytes];
    LiveFrameAssembler::Result result = LiveFrameAssembler::Result::NeedMore;
    for (size_t offset = 0; offset < sizeof(liveFrameSource); offset += chunkSize) {
        const uint8_t len = static_cast<uint8_t>(std::min<size_t>(chunkSize, sizeof(liveFrameSource) - offset));
        const size_t n = buildLiveFrameChunk(chunk, seq, offset, liveFrameSource + offset, len);
        result = assembler.accept(chunk, n);
        if (offset + len < sizeof(liveFrameSource)) TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::NeedMore, result);
    }
    return result;
}

void test_live_frame_reassembles_in_order_chunks() {
    for (size_t i = 0; i < sizeof(liveFrameSource); ++i) liveFrameSource[i] = static_cast<uint8_t>(i * 7 + 3);
    LiveFrameAssembler assembler;
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::Complete, feedLiveFrame(assembler, 42, 240));
    TEST_ASSERT_EQUAL_MEMORY(liveFrameSource, assembler.data(), sizeof(liveFrameSource));
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::Complete, feedLiveFrame(assembler, 43, 20));
    TEST_ASSERT_EQUAL_MEMORY(liveFrameSource, assembler.data(), sizeof(liveFrameSource));
}

void test_live_frame_rejects_gaps_bad_checksum_and_wrong_sequence() {
    const uint8_t data[4] = {1, 2, 3, 4};
    uint8_t chunk[16];
    LiveFrameAssembler assembler;
    size_t n = buildLiveFrameChunk(chunk, 7, 0, data, 4);
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::NeedMore, assembler.accept(chunk, n));
    n = buildLiveFrameChunk(chunk, 7, 8, data, 4); // gap: expected offset 4
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::OutOfOrder, assembler.accept(chunk, n));
    n = buildLiveFrameChunk(chunk, 7, 4, data, 4); // partial frame was dropped
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::OutOfOrder, assembler.accept(chunk, n));

    n = buildLiveFrameChunk(chunk, 8, 0, data, 4);
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::NeedMore, assembler.accept(chunk, n));
    n = buildLiveFrameChunk(chunk, 9, 4, data, 4); // wrong sequence
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::OutOfOrder, assembler.accept(chunk, n));

    n = buildLiveFrameChunk(chunk, 10, 0, data, 4);
    chunk[n - 2] ^= 0xff;
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::BadChecksum, assembler.accept(chunk, n));
    n = buildLiveFrameChunk(chunk, 10, 0, data, 3); // odd length
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::BadFrame, assembler.accept(chunk, n));
    n = buildLiveFrameChunk(chunk, 10, LiveFrameAssembler::kFrameBytes - 2, data, 4); // past the end
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::BadFrame, assembler.accept(chunk, n));
}

void test_live_frame_restart_at_offset_zero_discards_partial() {
    const uint8_t data[4] = {9, 9, 9, 9};
    uint8_t chunk[16];
    LiveFrameAssembler assembler;
    size_t n = buildLiveFrameChunk(chunk, 1, 0, data, 4);
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::NeedMore, assembler.accept(chunk, n));
    for (size_t i = 0; i < sizeof(liveFrameSource); ++i) liveFrameSource[i] = static_cast<uint8_t>(255 - i);
    TEST_ASSERT_EQUAL(LiveFrameAssembler::Result::Complete, feedLiveFrame(assembler, 2, 240));
    TEST_ASSERT_EQUAL_MEMORY(liveFrameSource, assembler.data(), sizeof(liveFrameSource));
}

void test_commit_live_frame_replaces_canvas_and_requests_redraw() {
    auto& canvas = EffectManager::getInstance().getCustomEffect();
    TEST_ASSERT_TRUE(canvas.resetToBlankCanvas());
    DeviceSettings settings;
    canvas.update(settings);
    uint16_t frame[64 * 32];
    for (int i = 0; i < 64 * 32; ++i) frame[i] = 0xf800; // red, little-endian in memory
    frame[5 * 64 + 7] = 0x001f;
    TEST_ASSERT_FALSE(canvas.commitLiveFrame(reinterpret_cast<const uint8_t*>(frame), sizeof(frame) - 2));
    TEST_ASSERT_TRUE(canvas.commitLiveFrame(reinterpret_cast<const uint8_t*>(frame), sizeof(frame)));
    TEST_ASSERT_TRUE(LiveCanvasTestProbe::dirty(canvas));
    TEST_ASSERT_EQUAL_HEX16(0xf800, LiveCanvasTestProbe::pixel(canvas, 0, 0));
    TEST_ASSERT_EQUAL_HEX16(0x001f, LiveCanvasTestProbe::pixel(canvas, 7, 5));
    const uint8_t green[] = {3, 3, 0, 255, 0}; // later batches draw on top of the frame
    TEST_ASSERT_TRUE(canvas.drawLiveBatch(green, 1));
    TEST_ASSERT_EQUAL_HEX16(0x07e0, LiveCanvasTestProbe::pixel(canvas, 3, 3));
    TEST_ASSERT_EQUAL_HEX16(0xf800, LiveCanvasTestProbe::pixel(canvas, 4, 3));
}

void setup() {
    delay(1500);
    UNITY_BEGIN();
    RUN_TEST(test_live_frame_reassembles_in_order_chunks);
    RUN_TEST(test_live_frame_rejects_gaps_bad_checksum_and_wrong_sequence);
    RUN_TEST(test_live_frame_restart_at_offset_zero_discards_partial);
    RUN_TEST(test_commit_live_frame_replaces_canvas_and_requests_redraw);
    RUN_TEST(test_factory_reset_requires_continuous_five_second_hold);
    RUN_TEST(test_factory_reset_short_press_release_and_bounce_cancel_hold);
    RUN_TEST(test_factory_reset_survives_millis_wrap_and_requires_release_after_reboot);
    RUN_TEST(test_repeated_mode_selection_preserves_previous_strokes);
    RUN_TEST(test_batches_invalidate_renderer_and_reject_invalid_batch_atomically);
    UNITY_END();
}
void loop() {}
