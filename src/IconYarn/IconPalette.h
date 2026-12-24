#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace window_sweaters::icon_yarn {

inline constexpr std::size_t IconSide = 48;
inline constexpr std::size_t IconPixelCount = IconSide * IconSide;

struct PremultipliedRgba8 {
    std::uint8_t r{}, g{}, b{}, a{};
    bool operator==(const PremultipliedRgba8&) const = default;
};
using IconPixels = std::array<PremultipliedRgba8, IconPixelCount>;

struct SampledPalette {
    std::uint32_t baseArgb{};
    std::uint32_t contrastArgb{};
    std::uint32_t accentArgb{};
    std::string glyph;
    std::uint32_t seed{};
    bool operator==(const SampledPalette&) const = default;
};

enum class FallbackReason {
    InvalidPixels,
    InsufficientColorCoverage,
    IconUnavailable,
    UnsupportedSource,
    SourceTooLarge,
    InvalidResource,
    DecodeFailed,
    DeadlineExceeded,
    Cancelled,
    ResourceLimit,
    QueryFailed
};

struct Fallback {
    FallbackReason reason;
    std::uint32_t nativeError{};
    bool operator==(const Fallback&) const = default;
};
using PaletteResult = std::variant<SampledPalette, Fallback>;
using PixelResult = std::variant<IconPixels, Fallback>;

PaletteResult SamplePalette(std::span<const PremultipliedRgba8> pixels, std::string_view canonicalAppIdentity);
std::uint32_t FallbackAccent(std::uint32_t baseArgb, std::uint32_t contrastArgb) noexcept;
std::uint32_t ZigzagContrast(std::uint32_t opaqueArgb) noexcept;

}
