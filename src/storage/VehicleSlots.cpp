#include "VehicleSlots.h"
#include "StorageManager.h"
#include <Preferences.h>
#include <string.h>

namespace {
struct Record { uint8_t magic, version, slot, preset, checksum; };
Record makeRecord(uint8_t slot, uint8_t preset) {
    return {0x53, 1, slot, preset, uint8_t(0x53 ^ 1 ^ slot ^ preset ^ 0xa5)};
}
bool readRecord(const String& path, uint8_t slot, uint8_t preset) {
    File f = SPIFFS.open(path, FILE_READ);
    Record r{};
    bool ok = f && f.size() == sizeof(r) && f.read((uint8_t*)&r, sizeof(r)) == sizeof(r);
    f.close();
    const Record expected = makeRecord(slot, preset);
    return ok && memcmp(&r, &expected, sizeof(r)) == 0;
}
String pathFor(uint8_t slot, uint8_t bank) { return "/slot_" + String(slot) + "_" + String(bank) + ".bin"; }
}

VehicleSlots& VehicleSlots::getInstance() { static VehicleSlots instance; return instance; }

const char* VehicleSlots::name(uint8_t slot) {
    static const char* names[] = {"idle", "left", "right", "hazard", "reverse"};
    return slot < SLOT_COUNT ? names[slot] : "invalid";
}

int VehicleSlots::slotFromName(const char* slotName) {
    if (!slotName) return -1;
    for (int i = 0; i < SLOT_COUNT; ++i) {
        if (strcmp(slotName, name(i)) == 0) return i;
    }
    return -1;
}

const char* VehicleSlots::customImagePath(uint8_t slot) {
    switch (slot) {
        case 1: return "/can_left.bin";
        case 2: return "/can_right.bin";
        case 3: return "/can_hazard.bin";
        case 4: return "/can_reverse.bin";
        default: return nullptr;
    }
}

void VehicleSlots::init() {
    if (!mutex) mutex = xSemaphoreCreateMutex();
    for (auto& value : selected) value = 0;
    for (auto& present : customPresent) present = false;

    Preferences prefs;
    if (prefs.begin("vehicle_slots", true)) {
        for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
            const String key = "s" + String(i);
            const uint8_t committed = prefs.getUChar(key.c_str(), 0xff);
            // bits: bank bit1, preset bit0. Missing/corrupt manifest -> built-in default.
            const uint8_t value = committed & 1, bank = (committed >> 1) & 1;
            if (committed < 4 && readRecord(pathFor(i, bank), i, value)) selected[i] = value;
        }
        prefs.end();
    }

    auto& storage = StorageManager::getInstance();
    if (storage.isAvailable()) {
        for (uint8_t i = 1; i < SLOT_COUNT; ++i) {
            const char* p = customImagePath(i);
            customPresent[i] = (p != nullptr && storage.hasPattern(p));
        }
    }
}

bool VehicleSlots::select(uint8_t slot, uint8_t value) {
    if (slot >= SLOT_COUNT || value > 1 || !mutex || !StorageManager::getInstance().isAvailable()) return false;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    Preferences prefs;
    bool ok = prefs.begin("vehicle_slots", false);
    if (ok) {
        const String key = "s" + String(slot);
        const uint8_t old = prefs.getUChar(key.c_str(), 0);
        const uint8_t bank = ((old >> 1) & 1) ^ 1;
        const String path = pathFor(slot, bank);
        const Record record = makeRecord(slot, value);
        // Write inactive bank, verify, then atomically commit pointer in NVS.
        File f = SPIFFS.open(path, FILE_WRITE);
        ok = f && f.write((const uint8_t*)&record, sizeof(record)) == sizeof(record);
        f.flush(); f.close();
        ok = ok && readRecord(path, slot, value);
        if (ok) ok = prefs.putUChar(key.c_str(), (bank << 1) | value) == 1;
        prefs.end();
        if (ok) { selected[slot] = value; changed.fetch_add(1); }
    }
    xSemaphoreGive(mutex);
    return ok;
}

bool VehicleSlots::saveCustomImage(uint8_t slot, const ProjectionHeader& header, const uint8_t* rawData, size_t dataSize) {
    const char* path = customImagePath(slot);
    if (!path || !rawData || dataSize == 0 || !mutex) return false;
    if (header.frameCount == 0 || header.frameCount > MAX_CUSTOM_SLOT_FRAMES) return false;
    if (header.width == 0 || header.width > 64 || header.height == 0 || header.height > 32) return false;
    const size_t expectedBytes = static_cast<size_t>(header.frameCount) * header.width * header.height * sizeof(uint16_t);
    if (dataSize != expectedBytes) return false;

    auto& storage = StorageManager::getInstance();
    if (!storage.isAvailable()) return false;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(500)) != pdTRUE) return false;

    const bool ok = storage.savePattern(path, header, rawData, dataSize);
    if (ok) {
        customPresent[slot] = true;
        changed.fetch_add(1);
    }
    xSemaphoreGive(mutex);
    return ok;
}

bool VehicleSlots::loadCustomImage(uint8_t slot, ProjectionHeader& outHeader, std::vector<uint8_t>& outData) {
    const char* path = customImagePath(slot);
    if (!path || !mutex) return false;

    auto& storage = StorageManager::getInstance();
    if (!storage.isAvailable()) return false;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(200)) != pdTRUE) return false;

    bool ok = storage.loadPattern(path, outHeader, outData);
    if (ok) {
        const size_t expectedBytes = static_cast<size_t>(outHeader.frameCount) * outHeader.width * outHeader.height * sizeof(uint16_t);
        if (outHeader.frameCount == 0 || outHeader.frameCount > MAX_CUSTOM_SLOT_FRAMES ||
            outHeader.width == 0 || outHeader.width > 64 || outHeader.height == 0 || outHeader.height > 32 ||
            outData.size() < expectedBytes) {
            ok = false;
            outData.clear();
        }
    }
    if (!ok) {
        customPresent[slot] = false;
    }
    xSemaphoreGive(mutex);
    return ok;
}

bool VehicleSlots::clearCustomImage(uint8_t slot) {
    const char* path = customImagePath(slot);
    if (!path || !mutex) return false;

    auto& storage = StorageManager::getInstance();
    if (!storage.isAvailable()) return false;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(300)) != pdTRUE) return false;

    if (storage.hasPattern(path)) {
        storage.deletePattern(path);
    }
    customPresent[slot] = false;
    changed.fetch_add(1);
    xSemaphoreGive(mutex);
    return true;
}

bool VehicleSlots::clearAllCustomImages() {
    bool allOk = true;
    for (uint8_t i = 1; i < SLOT_COUNT; ++i) {
        if (!clearCustomImage(i)) allOk = false;
    }
    return allOk;
}
