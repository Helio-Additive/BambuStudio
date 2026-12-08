#include <catch2/catch.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Utils.hpp"
#include "miniz/miniz.h"

#include <boost/filesystem/operations.hpp>
#include <fstream>

using namespace Slic3r;

// The standard member must stay printable even for consumers that do not
// understand Helio's optional preview entry (including printer firmware).
TEST_CASE("Bambu 3MF keeps annotated preview separate from printer payload", "[3mf][helio]")
{
    namespace fs = boost::filesystem;
    // Missing: the plate names a preview file that is no longer on disk.
    enum class Preview { Absent, OnDisk, Missing };
    const Preview preview_state = GENERATE(Preview::Absent, Preview::OnDisk, Preview::Missing);
    // The 3MF sent to the printer leaves out the preview.
    const bool printer_bundle = GENERATE(false, true);
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("helio-3mf-%%%%-%%%%");
    fs::create_directories(dir);
    struct Cleanup {
        fs::path path;
        ~Cleanup() { boost::system::error_code ec; fs::remove_all(path, ec); }
    } cleanup{dir};
    const std::string printable = "G1 X10 Y20 E1\n";
    const std::string preview = "G1 X10 Y20 E1 ; (wr=0.7)\n";
    const auto print_path = (dir / "print.gcode").string();
    const auto preview_path = (dir / "preview.gcode").string();
    std::ofstream(print_path, std::ios::binary) << printable;
    if (preview_state == Preview::OnDisk)
        std::ofstream(preview_path, std::ios::binary) << preview;

    Model model;
    // The writer stages config files in the model's backup folder.
    model.set_backup_path((dir / "backup").string());
    DynamicPrintConfig config;
    config.apply(FullPrintConfig::defaults());
    PlateData plate;
    plate.plate_index = 0;
    plate.is_sliced_valid = true;
    plate.gcode_file = print_path;
    if (preview_state != Preview::Absent)
        plate.preview_gcode_file = preview_path;
    const auto archive_path = (dir / "test.gcode.3mf").string();
    StoreParams params;
    params.path = archive_path.c_str();
    params.model = &model;
    params.config = &config;
    params.plate_data_list = {&plate};
    params.strategy = SaveStrategy::WithGcode | SaveStrategy::SkipModel | SaveStrategy::SkipAuxiliary | SaveStrategy::Silence;
    if (printer_bundle)
        params.strategy = params.strategy | SaveStrategy::SkipPreviewGcode;
    REQUIRE(store_bbs_3mf(params));

    mz_zip_archive zip{};
    REQUIRE(mz_zip_reader_init_file(&zip, archive_path.c_str(), 0));
    struct CloseZip {
        mz_zip_archive* zip;
        ~CloseZip() { mz_zip_reader_end(zip); }
    } close_zip{&zip};
    auto read_member = [&](const char* name) {
        size_t size = 0;
        void* bytes = mz_zip_reader_extract_file_to_heap(&zip, name, &size, 0);
        REQUIRE(bytes != nullptr);
        std::string result(static_cast<const char*>(bytes), size);
        mz_free(bytes);
        return result;
    };
    CHECK(read_member("Metadata/plate_1.gcode") == printable);
    const auto metadata = read_member("Metadata/model_settings.config");
    if (preview_state == Preview::OnDisk && !printer_bundle) {
        CHECK(read_member("Metadata/plate_1.gcode.preview") == preview);
    } else {
        CHECK(mz_zip_reader_locate_file(&zip, "Metadata/plate_1.gcode.preview", nullptr, 0) < 0);
    }
    // The preview is found by its entry name; it has no metadata key.
    CHECK(metadata.find("helio_preview_gcode_file") == std::string::npos);
    CHECK(metadata.find(".gcode.preview") == std::string::npos);
    CHECK((read_member("[Content_Types].xml").find("Extension=\"preview\"") == std::string::npos) == printer_bundle);
    CHECK(metadata.find("key=\"gcode_file\" value=\"Metadata/plate_1.gcode\"") != std::string::npos);

    Model imported_model;
    DynamicPrintConfig imported_config;
    PlateDataPtrs imported_plates;
    struct ReleasePlates {
        PlateDataPtrs* plates;
        ~ReleasePlates() { release_PlateData_list(*plates); }
    } release_plates{&imported_plates};
    Semver version;
    std::ifstream input(archive_path, std::ios::binary);
    REQUIRE(load_gcode_3mf_from_stream(input, &imported_config, &imported_model, &imported_plates, &version));
    REQUIRE(imported_plates.size() == 1);
    CHECK(imported_plates.front()->gcode_file == "Metadata/plate_1.gcode");
    CHECK(imported_plates.front()->preview_gcode_file.empty());
}

// Ported from OrcaSlicer. The reader finds the preview by its entry name, next to the printable entry.
TEST_CASE("Sliced 3MF keeps preview G-code separate from printable G-code", "[3mf][helio]")
{
    const auto temp_dir = boost::filesystem::temp_directory_path();
    Model model;
    model.set_backup_path((temp_dir / boost::filesystem::unique_path("bambu-3mf-%%%%-%%%%")).string());
    const std::string dir = model.get_backup_path("Metadata");
    const std::string archive = dir + "/sliced.gcode.3mf";
    const std::string printable = "G1 X10 Y10 E1\n";
    const std::string preview = "G1 X20 Y20 E2\n";

    PlateData first_plate, second_plate;
    first_plate.plate_index = 0;
    first_plate.is_sliced_valid = true;
    first_plate.gcode_file = dir + "/print.gcode";
    first_plate.preview_gcode_file = dir + "/preview.gcode";
    save_string_file(first_plate.gcode_file, printable);
    save_string_file(first_plate.preview_gcode_file, preview);

    second_plate.plate_index = 1;
    second_plate.is_sliced_valid = true;
    second_plate.gcode_file = first_plate.gcode_file;

    DynamicPrintConfig config;
    config.apply(FullPrintConfig::defaults());
    StoreParams params;
    params.path = archive.c_str();
    params.model = &model;
    params.config = &config;
    params.plate_data_list = { &first_plate, &second_plate };
    params.strategy = SaveStrategy::WithGcode | SaveStrategy::SkipModel | SaveStrategy::Silence;
    const bool printer_bundle = GENERATE(false, true);
    if (printer_bundle)
        params.strategy = params.strategy | SaveStrategy::SkipPreviewGcode;
    REQUIRE(store_bbs_3mf(params));

    Model imported;
    imported.set_backup_path((temp_dir / boost::filesystem::unique_path("bambu-3mf-%%%%-%%%%")).string());
    DynamicPrintConfig imported_config;
    ConfigSubstitutionContext context{ ForwardCompatibilitySubstitutionRule::Disable };
    std::vector<Preset*> presets;
    Semver version;
    PlateDataPtrs plates;
    struct ReleasePlates {
        PlateDataPtrs* plates;
        ~ReleasePlates() { release_PlateData_list(*plates); }
    } release_plates{&plates};
    REQUIRE(load_bbs_3mf(archive.c_str(), &imported_config, &context, &imported, &plates, &presets, nullptr, &version, nullptr,
                         LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
    REQUIRE(plates.size() == 2);

    std::string bytes;
    for (const PlateData* plate : plates) {
        REQUIRE(boost::filesystem::path(plate->gcode_file).extension() == ".gcode");
        load_string_file(plate->gcode_file, bytes);
        CHECK(bytes == printable);
    }
    CHECK(plates[1]->preview_gcode_file.empty());
    if (printer_bundle) {
        CHECK(plates[0]->preview_gcode_file.empty());
    } else {
        REQUIRE_FALSE(plates[0]->preview_gcode_file.empty());
        load_string_file(plates[0]->preview_gcode_file, bytes);
        CHECK(bytes == preview);
    }
}
