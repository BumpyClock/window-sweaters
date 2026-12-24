#pragma once

#include "BaseOverride.h"
#include "IconAppearance.h"
#include "ImportedAppearance.h"
#include "..\Contracts\Configuration.h"
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace window_sweaters::integration {

enum class AppearanceTarget { Host, Preview };

class ConfiguredAppearance {
    const ImportedAppearance* imported_;
    AppearanceTarget target_;
    std::optional<std::uint32_t> overrideBase_;
    knitting::TileSpec tile;
    ChartRecolor recolor = ChartRecolor::Preserve;

public:
    ConfiguredAppearance(const contracts::Configuration& configuration, const ImportedAppearance* imported,
        AppearanceTarget target) : imported_(imported), target_(target) {
        if (!contracts::Valid(configuration))
            throw std::invalid_argument(target == AppearanceTarget::Preview
                ? "Invalid preview configuration" : "Invalid host appearance configuration");
        if (configuration.base_override) overrideBase_ = configuration.base_override_argb;
        tile.bandDip = configuration.border_width_dip;
        tile.baseArgb = configuration.yarn_argb;
        tile.gauge.rows = configuration.stitch_rows;
        tile.stitch = static_cast<knitting::Stitch>(configuration.stitch_style);
        tile.material = static_cast<knitting::Material>(configuration.material_style);
        if (!configuration.imports.selected_id.empty()) {
            if (!UseImported(configuration.imports.selected_id)) throw std::invalid_argument(target == AppearanceTarget::Preview
                ? "Selected imported preview is not available in a matching saved catalogue"
                : "Selected imported chart is unavailable");
        } else if (configuration.design_selection == contracts::DesignSelection::original) {
            UseTheme(configuration.design_id.c_str());
        }
    }

    bool HasChart() const noexcept { return tile.chart != nullptr; }
    void SetBase(std::uint32_t base) noexcept { tile.baseArgb = base; }

    bool UseImported(const std::string& id, std::uint64_t revision = 0) {
        auto chart = imported_ ? imported_->Find(id, revision) : nullptr;
        if (!chart) return false;
        tile.chart = std::move(chart);
        recolor = ChartRecolor::Preserve;
        return true;
    }

    std::uint32_t UseTheme(const char* id) {
        const auto theme = designs::ws_design_theme_by_id(id);
        const auto chart = theme ? designs::ws_design_chart_by_name(theme->chart_name) : nullptr;
        if (!chart) throw std::invalid_argument(target_ == AppearanceTarget::Preview
            ? "Original design chart is unavailable" : "Host design chart is unavailable");
        UseAuthored(*chart, theme->id, colorways::ChartColorPolicy::LiteralAuthored);
        return theme->base_argb;
    }

    void UseAuthored(const designs::ChartView& chart, std::string_view id, colorways::ChartColorPolicy policy) {
        tile.chart = imported_ ? imported_->Named(chart.name) : nullptr;
        if (tile.chart) {
            recolor = ChartRecolor::Preserve;
            return;
        }
        if (policy != colorways::ChartColorPolicy::LiteralAuthored)
            throw std::invalid_argument("Unsupported authored chart color policy");
        tile.chart = knitting::MakeDesignChart(chart, std::string(id));
        recolor = ChartRecolor::Adapt;
    }

    void UseZigzag(std::uint32_t contrast) {
        tile.chart = MakeGeneratedChart("zigzag", contrast);
        recolor = ChartRecolor::Contrast;
    }

    void UseMotif(const colorways::GeneratedPattern& pattern, std::uint32_t contrast, std::uint32_t accent) {
        tile.chart = MakeMotifChart(pattern.seed, pattern.glyph, contrast, accent);
        recolor = ChartRecolor::Adapt;
    }

    knitting::TileSpec Finish(const colorways::ResolvedAppearance& resolved) && {
        tile.baseArgb = resolved.base_argb;
        if (resolved.color_source == colorways::ColorSource::Personal) overrideBase_.reset();
        if (resolved.chart_colors == colorways::ChartColorPolicy::NoChart) recolor = ChartRecolor::Preserve;
        return std::move(*this).Finish();
    }

    knitting::TileSpec Finish() && {
        if (overrideBase_)
            tile = OverrideBase(std::move(tile), *overrideBase_, recolor, icon_yarn::ZigzagContrast(*overrideBase_));
        return knitting::NormalizeTileSpec(std::move(tile));
    }
};

}
