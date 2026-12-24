#pragma once

#include "..\Contracts\Configuration.h"
#include "..\Colorways\Resolver.h"
#include "..\Knitting\KnitTile.h"
#include "..\Integration\IconAppearance.h"
#include "..\Integration\ConfiguredAppearance.h"
#include <stdexcept>
#include <utility>

namespace window_sweaters::host {

inline knitting::TileSpec MakeAppearance(const contracts::Configuration& configuration,
    const integration::ImportedAppearance* imported=nullptr) {
    return integration::ConfiguredAppearance(configuration, imported, integration::AppearanceTarget::Host).Finish();
}

class AppearanceResolutionError final : public std::invalid_argument {
public:
    explicit AppearanceResolutionError(colorways::ResolutionError error)
        : std::invalid_argument(Message(error)), error_(error) {}
    colorways::ResolutionError Error() const noexcept { return error_; }
private:
    static const char* Message(colorways::ResolutionError error) noexcept {
        switch (error) {
        case colorways::ResolutionError::UnknownTheme: return "Host ByApp resolution: UnknownTheme";
        case colorways::ResolutionError::UnknownChart: return "Host ByApp resolution: UnknownChart";
        case colorways::ResolutionError::InvalidColor: return "Host ByApp resolution: InvalidColor";
        case colorways::ResolutionError::InvalidPersonalChart: return "Host ByApp resolution: InvalidPersonalChart";
        case colorways::ResolutionError::InvalidBasket: return "Host ByApp resolution: InvalidBasket";
        }
        return "Host ByApp resolution: invalid error";
    }
    colorways::ResolutionError error_;
};

inline knitting::TileSpec MakeByAppAppearance(const contracts::Configuration& configuration,
    const colorways::ResolutionResult& resolution, const integration::ImportedAppearance* imported=nullptr) {
    if (!contracts::PerApplication(configuration.design_selection) && !imported)
        throw std::invalid_argument("Automatic appearance requires per-application configuration");
    integration::ConfiguredAppearance appearance(configuration, imported, integration::AppearanceTarget::Host);
    if (const auto* error = std::get_if<colorways::ResolutionError>(&resolution))
        throw AppearanceResolutionError(*error);
    const auto& resolved = std::get<colorways::ResolvedAppearance>(resolution);
    if ((resolved.base_argb >> 24) != 255)
        throw AppearanceResolutionError(colorways::ResolutionError::InvalidColor);
    std::string themeId;
    if (resolved.theme_id) {
        themeId = *resolved.theme_id;
        if (themeId.find('\0') != std::string::npos ||
            !designs::ws_design_theme_by_id(themeId.c_str()))
            throw AppearanceResolutionError(colorways::ResolutionError::UnknownTheme);
    }
    if (resolved.mapping && (!resolved.theme_id || *resolved.theme_id != resolved.mapping->theme_id))
        throw AppearanceResolutionError(colorways::ResolutionError::UnknownTheme);
    if (const auto* authored = std::get_if<colorways::AuthoredChart>(&resolved.pattern)) {
        const auto* chart = designs::ws_design_chart_by_name(authored->name.c_str());
        if (!chart || authored->name.find('\0') != std::string::npos)
            throw AppearanceResolutionError(colorways::ResolutionError::UnknownChart);
        appearance.UseAuthored(*chart, themeId.empty() ? authored->name : themeId, resolved.chart_colors);
    } else if (std::holds_alternative<colorways::ZigzagPattern>(resolved.pattern)) {
        if (resolved.chart_colors != colorways::ChartColorPolicy::GeneratedContrast || !resolved.contrast_argb)
            throw AppearanceResolutionError(colorways::ResolutionError::InvalidColor);
        appearance.UseZigzag(*resolved.contrast_argb);
    } else if (const auto* generated = std::get_if<colorways::GeneratedPattern>(&resolved.pattern)) {
        if (resolved.chart_colors != colorways::ChartColorPolicy::GeneratedContrast ||
            !resolved.contrast_argb || !resolved.accent_argb)
            throw AppearanceResolutionError(colorways::ResolutionError::InvalidColor);
        appearance.UseMotif(*generated, *resolved.contrast_argb, *resolved.accent_argb);
    } else if (const auto* personal=std::get_if<colorways::PersonalChart>(&resolved.pattern)) {
        if (resolved.chart_colors != colorways::ChartColorPolicy::PreservePersonalPixels ||
            !appearance.UseImported(personal->id, personal->revision))
            throw AppearanceResolutionError(colorways::ResolutionError::InvalidPersonalChart);
    } else if (!std::holds_alternative<colorways::PlainPattern>(resolved.pattern) ||
               resolved.chart_colors != colorways::ChartColorPolicy::NoChart) {
        throw std::invalid_argument("Host personal pattern adaptation is unavailable");
    }
    return std::move(appearance).Finish(resolved);
}

inline knitting::TileSpec MakeAppearance(const contracts::Configuration& configuration,
    const applications::AppIdentity& application, const colorways::WindowsInstallRoots& roots,
    const std::optional<colorways::AutomaticAppearance>& automatic = {},
    std::span<const colorways::PersonalRule> personal = {},
    const integration::ImportedAppearance* imported=nullptr) {
    const bool per_app=contracts::PerApplication(configuration.design_selection);
    if (!per_app && (!imported || imported->Personal().empty()))
        return MakeAppearance(configuration,imported);
    if (imported) personal=imported->Personal();
    colorways::ResolverSettings settings;
    if (!configuration.imports.selected_id.empty()) {
        auto chart=imported?imported->Find(configuration.imports.selected_id):nullptr;
        if (!chart) throw AppearanceResolutionError(colorways::ResolutionError::InvalidPersonalChart);
        settings.global_pattern=colorways::PersonalChart{chart->semanticId,chart->contentRevision};
    } else if (configuration.design_selection == contracts::DesignSelection::original)
        settings.design=colorways::SelectedTheme{configuration.design_id};
    else if (configuration.design_selection == contracts::DesignSelection::plain)
        settings.global_pattern=colorways::PlainPattern{};
    else if (configuration.design_selection == contracts::DesignSelection::shared_zigzag)
        settings.global_pattern = colorways::ZigzagPattern{};
    auto resolved=colorways::ResolveAppearance(&application,settings,personal,roots,automatic);
    if (!per_app)
        if (auto appearance=std::get_if<colorways::ResolvedAppearance>(&resolved);
            appearance && appearance->color_source!=colorways::ColorSource::Personal)
            appearance->base_argb=configuration.yarn_argb;
    return MakeByAppAppearance(configuration,resolved,imported);
}

}
