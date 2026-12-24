#pragma once
#include "Protocol.h"
#include <optional>

namespace window_sweaters::contracts {
inline std::optional<Configuration> ConfigurationForCommit(Configuration const& current,Message const& request) {
    if (current.revision==UINT64_MAX || request.configuration.revision!=current.revision) return {};
    Configuration next=request.operation==Operation::reset?Configuration{}:current;
    switch (request.operation) {
    case Operation::mutate:
        static_cast<AppearanceSettings&>(next)=request.configuration;
        if (next.design_selection!=current.design_selection || next.design_id!=current.design_id)
            next.imports.selected_id.clear();
        break;
    case Operation::reset:
        next.startup_desired=current.startup_desired;
        next.imports.high_water=current.imports.high_water;
        break;
    case Operation::startup:
        next.startup_desired=request.configuration.startup_desired;
        break;
    case Operation::eligibility: {
        auto applied=current.eligibility.Apply(request.eligibility);
        auto preferences=std::get_if<applications::EligibilityPreferences>(&applied);
        if (!preferences || !BoundedPreferences(*preferences)) return {};
        next.eligibility=std::move(*preferences);
        break;
    }
    case Operation::imports:
        if (std::holds_alternative<SelectPng>(request.import_edit)) {
            next.design_selection=DesignSelection::plain;
            next.design_id.clear();
        }
        break;
    default:
        return {};
    }
    next.revision=current.revision+1;
    return next;
}
}
