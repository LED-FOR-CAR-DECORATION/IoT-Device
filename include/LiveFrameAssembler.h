#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/**
 * Reassembles one 64x32 RGB565 live canvas frame from BLE 0x1B chunks.
 *
 * Chunk: [0xAA, 0x1B, seqHi, seqLo, offHi, offLo, len, data[len], xor, 0x55]
 *  - xor = XOR of every byte from the opcode through the last data byte.
 *  - off = byte offset in the 4096-byte frame; a chunk at off 0 starts a new frame.
 *  - Chunks must arrive in order (BLE keeps write order on one characteristic),
 *    so any gap drops the partial frame.
 *
 * No Arduino/BLE/display dependencies, so it can be unit-tested on its own.
 */
class LiveFrameAssembler {
public:
    static constexpr size_t kFrameBytes = 64 * 32 * 2;
    static constexpr size_t kMaxChunkData = 240;
    static constexpr size_t kOverheadBytes = 9; // 7 header + checksum + tail
    static constexpr uint8_t kOpcode = 0x1B;

    enum class Result : uint8_t { NeedMore, Complete, BadFrame, BadChecksum, OutOfOrder, NoMemory };

    LiveFrameAssembler() = default;
    LiveFrameAssembler(const LiveFrameAssembler&) = delete;
    LiveFrameAssembler& operator=(const LiveFrameAssembler&) = delete;
    ~LiveFrameAssembler() { release(); }

    Result accept(const uint8_t* frame, size_t length) {
        if (frame == nullptr || length < kOverheadBytes + 2) return Result::BadFrame;
        if (frame[0] != 0xAA || frame[1] != kOpcode || frame[length - 1] != 0x55) return Result::BadFrame;
        const size_t dataLength = frame[6];
        if (length != kOverheadBytes + dataLength) return Result::BadFrame;
        if (dataLength < 2 || dataLength > kMaxChunkData || (dataLength & 1) != 0) return Result::BadFrame;

        uint8_t checksum = 0;
        for (size_t i = 1; i < length - 2; ++i) checksum ^= frame[i];
        if (checksum != frame[length - 2]) { drop(); return Result::BadChecksum; }

        const uint16_t chunkSequence = peekSequence(frame, length);
        const size_t offset = (static_cast<size_t>(frame[4]) << 8) | frame[5];
        if ((offset & 1) != 0 || offset + dataLength > kFrameBytes) { drop(); return Result::BadFrame; }

        if (offset == 0) {
            if (buffer == nullptr) buffer = static_cast<uint8_t*>(malloc(kFrameBytes));
            if (buffer == nullptr) { drop(); return Result::NoMemory; }
            active = true;
            sequence = chunkSequence;
            received = 0;
        } else if (!active || chunkSequence != sequence || offset != received) {
            drop();
            return Result::OutOfOrder;
        }

        memcpy(buffer + offset, frame + 7, dataLength);
        received += dataLength;
        if (received < kFrameBytes) return Result::NeedMore;
        active = false;
        return Result::Complete;
    }

    // Valid only right after accept() returned Complete.
    const uint8_t* data() const { return buffer; }

    void release() {
        free(buffer);
        buffer = nullptr;
        drop();
    }

    static uint16_t peekSequence(const uint8_t* frame, size_t length) {
        return (frame != nullptr && length >= 4) ? static_cast<uint16_t>((frame[2] << 8) | frame[3]) : 0;
    }

    static const char* reason(Result result) {
        switch (result) {
            case Result::BadFrame: return "bad_frame";
            case Result::BadChecksum: return "bad_checksum";
            case Result::OutOfOrder: return "out_of_order";
            case Result::NoMemory: return "out_of_memory";
            default: return "unknown";
        }
    }

private:
    uint8_t* buffer = nullptr;
    uint16_t sequence = 0;
    size_t received = 0;
    bool active = false;

    void drop() {
        active = false;
        received = 0;
    }
};
