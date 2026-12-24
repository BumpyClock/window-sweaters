#pragma once

#include "Preparation.h"
#include <windows.h>

namespace window_sweaters::icon_yarn {

PixelResult PixelsFromOwnedIcon(HICON icon);

PaletteResult SampleExecutableIcon(const IconInput& input, std::stop_token stop,
                                  std::chrono::steady_clock::time_point deadline);

std::uint64_t ExecutableBytesRead() noexcept;

}
