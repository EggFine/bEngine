#pragma once

#include <cstdint>

namespace be {

enum class DlssMode { Native, DLAA, Quality, Balanced, Performance };
enum class FsrMode { Off, Quality, Balanced, Performance, UltraPerformance, NativeAA };
enum class LatencyMode { Off, On, Boost };
enum class DisplayOutput { SDR, HDR10, ScRGB };

} // namespace be
