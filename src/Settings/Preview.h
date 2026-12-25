#pragma once
#include "..\Configuration\ImportState.h"
#include "..\Rendering\KnitPreparation.h"
#include "..\Integration\ImportedAppearance.h"
#include <functional>
#include <memory>
#include <string>

namespace window_sweaters::settings {
knitting::TileSpec MakeAppearance(contracts::Configuration const& configuration,
    integration::ImportedAppearance const* imported=nullptr);
struct PreviewResult {
    std::uint64_t generation=0;
    contracts::Configuration configuration;
    knitting::RasterImage image;
    std::wstring error;
};
class Preview {
public:
    using Render=std::function<knitting::RasterImage(rendering::KnitPerimeter const&)>;
    using RenderFactory=std::function<Render()>;
    explicit Preview(std::function<void(std::shared_ptr<PreviewResult const>)> publish,RenderFactory render_factory={});
    ~Preview();
    // The catalogue must hold every chart listed in configuration.imports.
    std::uint64_t Submit(contracts::Configuration const& configuration,configuration::CatalogueSnapshot catalogue);
    void Stop() noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
