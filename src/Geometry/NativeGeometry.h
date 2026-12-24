// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include "Geometry.h"

namespace window_sweaters::geometry {

WindowQuery QueryWindowGeometry(HWND window) noexcept;

}
