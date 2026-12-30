#pragma once
#include "SampleData.h"
#include <array>
#include <string_view>

namespace son
{
inline constexpr std::array<const char*, 6> kDrumNames { "kick", "snare", "clap", "hat", "openhat", "808" };
/** Synthesizes a starter drum sound, or returns null for an unknown name. */
SamplePtr makeDrum (std::string_view name);
} // namespace son
