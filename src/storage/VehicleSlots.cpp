#include "VehicleSlots.h"
#include "StorageManager.h"
#include <Preferences.h>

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
    return slot < 5 ? names[slot] : "invalid";
}
void VehicleSlots::init() {
    if (!mutex) mutex = xSemaphoreCreateMutex();
    for (auto& value : selected) value = 0;
    Preferences prefs;
    if (!prefs.begin("vehicle_slots", true)) return;
    for (uint8_t i = 0; i < 5; ++i) {
        const String key = "s" + String(i);
        const uint8_t committed = prefs.getUChar(key.c_str(), 0xff);
        // bits: bank bit1, preset bit0. Missing/corrupt manifest -> built-in default.
        const uint8_t value = committed & 1, bank = (committed >> 1) & 1;
        if (committed < 4 && readRecord(pathFor(i, bank), i, value)) selected[i] = value;
    }
    prefs.end();
}
bool VehicleSlots::select(uint8_t slot, uint8_t value) {
    if (slot >= 5 || value > 1 || !mutex || !StorageManager::getInstance().isAvailable()) return false;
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
