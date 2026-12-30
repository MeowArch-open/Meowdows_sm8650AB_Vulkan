// G280 UMA probe reports the ACPI hardware ID as little-endian "ZRN0"
// and "280". The OS assigns the LUID at runtime, even after a restart.
constexpr uint32_t vendor = 0x304e525a, deviceId = 0x00303832;

