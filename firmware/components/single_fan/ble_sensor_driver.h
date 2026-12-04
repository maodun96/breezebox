#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace fan_core {
enum class SensorSource : uint8_t { INTERNAL, EXTERNAL };
struct ExtSensorConfig {
  bool bound{};
  std::array<char, 24> driver{};
  std::array<char, 18> mac{};
  std::array<char, 32> name{};
};
struct BleSample {
  float temperature{}, humidity{};
  int mv{-1}, pct{-1};  // Negative means absent; zero is a valid advertised value.
};
enum class BleMode { PASSIVE_ADV };
struct BleSensorDriver {
  const char *id, *model_zh, *model_en;
  BleMode mode;
  uint16_t service_uuid;
};
inline constexpr BleSensorDriver drivers[] = {{
  "bthome", "BTHome 温湿度计", "BTHome Sensor", BleMode::PASSIVE_ADV, 0xFCD2
}};

inline int cr2032_percent(int mv) {
  if (mv <= 2500) return 0;
  if (mv < 2700) return (mv - 2500) * 20 / 200;
  if (mv < 2800) return 20 + (mv - 2700) * 30 / 100;
  if (mv < 2900) return 50 + (mv - 2800) * 30 / 100;
  if (mv < 3000) return 80 + (mv - 2900) * 20 / 100;
  return 100;
}

inline size_t bthome_width(uint8_t id) {
  if ((id >= 0x0F && id <= 0x11) || (id >= 0x15 && id <= 0x2F)) return 1;
  switch (id) {
    case 0x00: case 0x01: case 0x09: case 0x3A: case 0x46: case 0x57: case 0x58:
    case 0x59: case 0x60: case 0x64: case 0x65: case 0x67: return 1;
    case 0x02: case 0x03: case 0x06: case 0x07: case 0x08: case 0x0C:
    case 0x0D: case 0x0E: case 0x12: case 0x13: case 0x14: case 0x3C:
    case 0x3D: case 0x3F: case 0x40: case 0x41: case 0x43: case 0x44:
    case 0x45: case 0x47: case 0x48: case 0x49: case 0x4A: case 0x51:
    case 0x52: case 0x56: case 0x5A: case 0x5D: case 0x5E: case 0x5F:
    case 0x61: case 0x66: case 0xF0: return 2;
    case 0x04: case 0x05: case 0x0A: case 0x0B: case 0x42: case 0x4B: case 0xF2: return 3;
    case 0x3E: case 0x4C: case 0x4D: case 0x4E: case 0x4F: case 0x50:
    case 0x55: case 0x5B: case 0x5C: case 0x62: case 0x63: case 0xF1: return 4;
    default: return 0;
  }
}

inline bool parse_bthome(uint16_t uuid, const uint8_t *b, size_t size, BleSample &out) {
  if (uuid != drivers[0].service_uuid || size < 2 || (b[0] >> 5) != 2 || (b[0] & 1)) return false;
  BleSample sample;
  bool temperature = false, humidity = false;
  for (size_t i = 1; i < size;) {
    const uint8_t id = b[i++];
    size_t width = bthome_width(id);
    if (id == 0x53 || id == 0x54 || id == 0x3B) {
      if (i == size) return false;
      width = id == 0x3B ? 2U + (b[i] & 0x1F) : 1U + b[i];
    } else if (!width) {
      break;  // Unknown length: retain complete measurements, never guess the next offset.
    }
    if (width > size - i) return false;
    const uint8_t *value = b + i;
    auto u16 = [&]() { return uint16_t(value[0] | (uint16_t(value[1]) << 8)); };
    switch (id) {
      case 0x01: if (value[0] <= 100) sample.pct = value[0]; break;
      case 0x02: case 0x45:
        sample.temperature = int16_t(u16()) / (id == 0x02 ? 100.f : 10.f);
        if (sample.temperature < -40 || sample.temperature > 85) return false;
        temperature = true;
        break;
      case 0x03: case 0x2E:
        sample.humidity = id == 0x03 ? u16() / 100.f : float(value[0]);
        if (sample.humidity > 100) return false;
        humidity = true;
        break;
      case 0x0C: sample.mv = u16(); break;
      case 0x4A: sample.mv = u16() * 100; break;
    }
    i += width;
  }
  if (!temperature || !humidity) return false;
  if (sample.pct < 0 && sample.mv >= 0) sample.pct = cr2032_percent(sample.mv);
  out = sample;
  return true;
}
inline const BleSensorDriver *driver_for(std::string_view id) {
  for (const auto &d : drivers) if (d.id == id) return &d;
  return nullptr;
}
inline bool valid_ext(const ExtSensorConfig &s) {
  if (!s.bound) return true;
  if (s.mac.back() || s.driver.back() || s.name.back() || !driver_for(s.driver.data())) return false;
  for (size_t i = 0; i < 17; ++i) {
    char c = s.mac[i];
    if (i % 3 == 2 ? c != ':' : !((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}
}
