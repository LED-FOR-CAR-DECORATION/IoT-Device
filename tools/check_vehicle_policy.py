"""Execute policy assertions in the C++ compiler, without needing an ESP32."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
compiler = Path.home() / ".platformio/packages/toolchain-xtensa-esp32/bin/xtensa-esp32-elf-g++.exe"
source = r'''
#include "VehicleCanProtocol.h"
#include "VehiclePolicy.h"
using namespace VehicleCan;
constexpr bool priority() {
    Snapshot s;
    if (display(s) != Display::Normal) return false;
    s.known = s.fromCan = true;
    if (display(s) != Display::Normal) return false; // speed zero is Idle
    s.turn = 1;
    if (display(s) != Display::Left) return false;
    s.reverse = true;
    if (display(s) != Display::Reverse) return false;
    s.turn = 3;
    if (display(s) != Display::Hazard) return false;
    s.known = false;
    return display(s) == Display::Normal;
}
constexpr bool decoder() {
    Snapshot s;
    uint8_t bytes[] = {1, 15, 55, 0, 255, 0, 0, 0};
    if (!decode(ID,false,false,8,bytes,100,s) || s.speed!=55 || !s.reverse || s.turn!=3) return false;
    if (decode(ID,true,false,8,bytes,200,s) || decode(ID,false,true,8,bytes,200,s)) return false;
    if (decode(ID+1,false,false,8,bytes,200,s) || decode(ID,false,false,7,bytes,200,s)) return false;
    bytes[0]=2;
    if (decode(ID,false,false,8,bytes,200,s)) return false;
    bytes[0]=1; bytes[7]=1;
    if (decode(ID,false,false,8,bytes,200,s)) return false;
    bytes[7]=0; bytes[2]=0xd1; bytes[3]=7;
    if (decode(ID,false,false,8,bytes,200,s) || s.receivedAt!=100) return false;
    bytes[2]=0; bytes[3]=0; bytes[1]=8; // legacy brake cannot alter display
    if (!decode(ID,false,false,8,bytes,300,s) || display(s)!=Display::Normal) return false;
    s.receivedAt=UINT32_MAX-100;
    return !expired(s,399) && expired(s,400);
}
constexpr bool speedRules() {
    SpeedWarning w;
    if (w.update(true,600,false,600,0)) return false;
    if (w.update(true,601,false,600,100)) return false;
    if (w.update(true,601,false,600,2099)) return false;
    if (!w.update(true,601,false,600,2100)) return false;
    if (w.update(true,580,false,600,2400) || !w.isActive()) return false;
    if (!w.update(true,580,false,600,3100)) return false;
    if (w.update(true,550,false,600,3200) || w.isActive()) return false;
    if (w.update(true,650,false,600,3300)) return false;
    if (w.update(true,650,false,600,5299)) return false;
    if (!w.update(true,650,false,600,5300)) return false;
    if (w.update(false,650,false,600,5400) || w.isActive()) return false;
    if (w.update(true,650,false,600,5500)) return false;
    if (w.update(true,650,true,600,7500) || w.isActive()) return false;
    if (w.update(true,750,false,700,8000)) return false;
    if (!w.update(true,750,false,700,10000)) return false;
    return !w.update(true,750,false,800,10100) && !w.isActive();
}
constexpr bool timerWrap() {
    SpeedWarning w;
    if (w.update(true,700,false,600,UINT32_MAX-1000)) return false;
    return w.update(true,700,false,600,999);
}
static_assert(priority(), "slot priorities or Idle incorrect");
static_assert(decoder(), "CAN validation, ignored brake, or timeout incorrect");
static_assert(speedRules(), "overspeed dwell, hysteresis, cancellation, or beep phase incorrect");
static_assert(timerWrap(), "overspeed millis wrap incorrect");
'''
with tempfile.TemporaryDirectory(prefix="vehicle-policy-") as folder:
    path = Path(folder) / "policy.cpp"
    path.write_text(source)
    subprocess.run([str(compiler), "-std=c++14", "-fsyntax-only", "-I", str(root / "include"), str(path)], check=True)
print("PASS: C++ constant-evaluated slot priorities, CAN validation, timeout, overspeed and timer wrap")
