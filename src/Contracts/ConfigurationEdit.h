#pragma once
#include "Configuration.h"
#include <optional>
#include <variant>

namespace window_sweaters::contracts {
struct AppearanceEdit { AppearanceSettings before, after; };
struct PauseEdit { bool paused{}; };
struct StartupEdit { startup::DesiredPreference desired{}; };
struct ResetEdit {};
using ConfigurationEdit = std::variant<AppearanceEdit, PauseEdit, StartupEdit, applications::EligibilityMutation,
    ImportMutation, ResetEdit>;

inline void MergeAppearance(Configuration& target, AppearanceEdit const& edit) {
    auto const& [before, after] = edit;
    auto field = [&](auto AppearanceSettings::* member) {
        if (before.*member != after.*member) target.*member = after.*member;
    };
    field(&AppearanceSettings::paused);
    field(&AppearanceSettings::border_width_dip);
    field(&AppearanceSettings::stitch_style);
    field(&AppearanceSettings::material_style);
    field(&AppearanceSettings::stitch_rows);
    field(&AppearanceSettings::yarn_argb);
    field(&AppearanceSettings::base_override);
    field(&AppearanceSettings::base_override_argb);
    if (before.design_selection != after.design_selection || before.design_id != after.design_id) {
        target.design_selection = after.design_selection;
        target.design_id = after.design_id;
        target.imports.selected_id.clear();
    }
}

inline std::optional<Configuration> ConfigurationForCommit(Configuration const& current, ConfigurationEdit const& edit) {
    if (current.revision == UINT64_MAX) return {};
    auto next = current;
    if (auto appearance = std::get_if<AppearanceEdit>(&edit)) MergeAppearance(next, *appearance);
    else if (auto pause = std::get_if<PauseEdit>(&edit)) next.paused = pause->paused;
    else if (auto startup = std::get_if<StartupEdit>(&edit)) next.startup_desired = startup->desired;
    else if (auto mutation = std::get_if<applications::EligibilityMutation>(&edit)) {
        auto applied = current.eligibility.Apply(*mutation);
        auto preferences = std::get_if<applications::EligibilityPreferences>(&applied);
        if (!preferences) return {};
        next.eligibility = std::move(*preferences);
    } else if (auto import = std::get_if<ImportMutation>(&edit)) {
        if (std::holds_alternative<SelectPng>(*import)) {
            next.design_selection = DesignSelection::plain;
            next.design_id.clear();
        }
    } else {
        static_assert(std::variant_size_v<ConfigurationEdit> == 6);
        next = {};
        next.startup_desired = current.startup_desired;
        next.imports.high_water = current.imports.high_water;
    }
    next.revision = current.revision + 1;
    if (!Valid(next)) return {};
    return next;
}
}
