#include <catch2/catch.hpp>

#include "slic3r/GUI/GCodeRenderer/BaseRenderer.hpp"

#include <array>
#include <cmath>

using namespace Slic3r;
using namespace Slic3r::GUI::gcode;

namespace {

// An extrusion without thermal index data, as the G-code parser stores it.
GCodeProcessorResult::MoveVertex extrusion()
{
    GCodeProcessorResult::MoveVertex move;
    move.type               = EMoveType::Extrude;
    move.thermal_index_min  = -200.0f;
    move.thermal_index_max  = -200.0f;
    move.thermal_index_mean = -200.0f;
    return move;
}

} // namespace

TEST_CASE("warpage validity filtering keeps color ranges finite", "[Helio][warpage]")
{
    GCodeProcessorResult result;
    for (float value : { 0.02f, INFINITY, -INFINITY, NAN, 0.09f, 0.2f }) {
        auto move = extrusion();
        move.warpage_layer_shrinkage = value;
        result.moves.push_back(move);
    }

    Ranges ranges;
    ranges.load_warpage(result);

    const auto& range =ranges.warpage[warpage_index(EViewType::WarpageLayerShrinkage)];
    REQUIRE(range.min == 0.02f);
    REQUIRE(range.max == 0.2f);
    for (int step = 0; step <= int(range.get_color_size()); ++step)
        REQUIRE(std::isfinite(range.get_value_at_step(step)));
}

TEST_CASE("all nine warpage fields reject non-finite values", "[Helio][warpage]")
{
    for (float invalid_value : { INFINITY, -INFINITY, NAN }) {
        auto move = extrusion();
        move.warpage_displacement    = invalid_value;
        move.warpage_disp_x          = invalid_value;
        move.warpage_disp_y          = invalid_value;
        move.warpage_disp_z          = invalid_value;
        move.warpage_risk            = invalid_value;
        move.warpage_ti_gradient     = invalid_value;
        move.warpage_thermal_strain  = invalid_value;
        move.warpage_hull_shrinkage  = invalid_value;
        move.warpage_layer_shrinkage = invalid_value;
        GCodeProcessorResult result;
        result.moves.push_back(move);

        Ranges ranges;
        ranges.load_warpage(result);

        for (size_t i = 0; i < ranges.warpage.size(); ++i) {
            REQUIRE_FALSE(ranges.warpage_available[i]);
            REQUIRE(ranges.warpage[i].get_color_at(invalid_value) == ColorRGBA::GRAY());
        }
    }
}

TEST_CASE("hull shrinkage coloring does not require thermal index data", "[Helio][warpage]")
{
    auto move = extrusion();
    move.warpage_hull_shrinkage = 0.2110f;
    GCodeProcessorResult result;
    result.moves.push_back(move);

    Ranges ranges;
    ranges.load_warpage(result);

    // Warpage views use only their own field; missing thermal index data is
    // not missing warpage data, and does not list the Thermal Index views.
    const size_t index = warpage_index(EViewType::WarpageHullShrinkage);
    REQUIRE_FALSE(ranges.thermal_index_available);
    REQUIRE(ranges.warpage_available[index]);
    REQUIRE(ranges.warpage[index].get_color_at(move.warpage_hull_shrinkage) != ColorRGBA::GRAY());

    result.moves.back().thermal_index_mean = 40.0f;
    ranges.load_warpage(result);
    REQUIRE(ranges.thermal_index_available);
}

TEST_CASE("warpage hull and layer shrinkage use distinct fields", "[Helio][warpage]")
{
    auto move = extrusion();
    move.warpage_hull_shrinkage  = 0.0311f;
    move.warpage_layer_shrinkage = 0.0003f;

    const auto values = move.warpage_values();
    REQUIRE_THAT(values[warpage_index(EViewType::WarpageHullShrinkage)], Catch::Matchers::WithinAbs(0.0311f, 0.000001f));
    REQUIRE_THAT(values[warpage_index(EViewType::WarpageLayerShrinkage)], Catch::Matchers::WithinAbs(0.0003f, 0.000001f));
}
