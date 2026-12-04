// HeadTrackingConfigTable against data/fixtures/canonical-ini/head-tracking, which the C#
// HeadTrackingConfigTableFixtures runs too, plus the argument checks, the hotkey defaults and a
// table over a Config derived from HeadTrackingConfig.

#include <cameraunlock/config/head_tracking_config_table.h>

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace cameraunlock::config;
using cameraunlock::HeadTrackingConfig;
using schema::Concept;

int g_failures = 0;

void Check(bool cond, const std::string& name) {
    if (cond) {
        std::cout << "  [PASS] " << name << "\n";
    } else {
        std::cout << "  [FAIL] " << name << "\n";
        ++g_failures;
    }
}

template <class F>
std::string Thrown(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument& e) {
        return e.what();
    }
    return "(nothing thrown)";
}

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

fs::path Root() { return fs::path(CAMERAUNLOCK_CANONICAL_INI_FIXTURES) / "head-tracking"; }

std::string ReadBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) throw std::runtime_error("cannot open fixture " + path.string());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::vector<std::string> SplitAt(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = text.find(separator, start);
        if (end == std::string::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
}

// The byte escape data/fixtures/canonical-ini/README.md defines.
std::string Unescape(const std::string& field) {
    std::string bytes;
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] != '\\') {
            bytes.push_back(field[i]);
        } else if (i + 1 < field.size() && field[i + 1] == '\\') {
            bytes.push_back('\\');
            ++i;
        } else if (i + 3 < field.size() && field[i + 1] == 'x') {
            bytes.push_back(static_cast<char>(std::stoi(field.substr(i + 2, 2), nullptr, 16)));
            i += 3;
        } else {
            throw std::runtime_error("bad escape in fixture field " + field);
        }
    }
    return bytes;
}

// "Name=value" per field row of an expected.tsv, in file order.
std::vector<std::string> ExpectedFields(const fs::path& path) {
    std::vector<std::string> fields;
    for (const std::string& line : SplitAt(ReadBytes(path), '\n')) {
        if (line.empty() || line[0] == '#') continue;
        const std::vector<std::string> row = SplitAt(line, '\t');
        if (row.size() != 3 || row[0] != "field") throw std::runtime_error("malformed row in " + path.string());
        fields.push_back(row[1] + "=" + Unescape(row[2]));
    }
    return fields;
}

// Each field a concept reaches, read straight off the struct rather than through the table, in
// the order of expected.tsv.
struct FieldRead {
    const char* name;
    std::function<std::string(const HeadTrackingConfig&)> render;
};

std::vector<FieldRead> Fields() {
    using H = HeadTrackingConfig;
    const auto b = [](bool v) { return BoolCodec().Render(v); };
    const auto i = [](int v) { return IntCodec<int>().Render(v); };
    const auto f = [](float v) { return FloatCodec().Render(v); };
    const auto k = [](const std::string& v) { return HotkeyCodec().Render(v); };
    return {
        {"UdpPort", [i](const H& c) { return i(c.udp_port); }},
        {"EnableOnStartup", [b](const H& c) { return b(c.enable_on_startup); }},
        {"LocalSmoothing", [f](const H& c) { return f(c.local_smoothing); }},
        {"RemoteSmoothing", [f](const H& c) { return f(c.remote_smoothing); }},
        {"Accela", [f](const H& c) { return f(c.accela); }},
        {"AccelaPlayers", [](const H& c) { return PlayerListCodec().Render(c.accela_players); }},
        {"WorldSpaceYaw", [b](const H& c) { return b(c.world_space_yaw); }},
        {"RotationEnabled", [b](const H& c) { return b(c.rotation_enabled); }},
        {"DataFreshnessMs", [i](const H& c) { return i(c.data_freshness_ms); }},
        {"PositionEnabled", [b](const H& c) { return b(c.position_enabled); }},
        {"TrueFreeLook", [b](const H& c) { return b(c.true_free_look); }},
        {"FreeLookMarker", [b](const H& c) { return b(c.free_look_marker); }},
        {"StockSights", [b](const H& c) { return b(c.stock_sights); }},
        {"PositionLimitX", [f](const H& c) { return f(c.position.limit_x); }},
        {"PositionLimitY", [f](const H& c) { return f(c.position.limit_y); }},
        {"PositionLimitYDown", [f](const H& c) { return f(c.position.limit_y_down); }},
        {"PositionLimitZ", [f](const H& c) { return f(c.position.limit_z); }},
        {"PositionLimitZBack", [f](const H& c) { return f(c.position.limit_z_back); }},
        {"CollisionEnabled", [b](const H& c) { return b(c.collision_enabled); }},
        {"CollisionMargin", [f](const H& c) { return f(c.lean_clamp.skin); }},
        {"CollisionChannel", [i](const H& c) { return i(c.collision_channel); }},
        {"CollisionReleaseSmoothing", [f](const H& c) { return f(c.lean_clamp.release_smoothing); }},
        {"ToggleKey", [k](const H& c) { return k(c.toggle_key_name); }},
        {"CycleTrackingModeKey", [k](const H& c) { return k(c.cycle_tracking_mode_key_name); }},
        {"YawModeKey", [k](const H& c) { return k(c.yaw_mode_key_name); }},
        {"TrueFreeLookKey", [k](const H& c) { return k(c.true_free_look_key_name); }},
        {"FirstPersonKey", [k](const H& c) { return k(c.first_person_key_name); }},
        {"LightMultiplier", [f](const H& c) { return f(c.light.multiplier); }},
        {"GameFov", [f](const H& c) { return f(c.game_fov); }},
        {"FrameRateUnlock", [b](const H& c) { return b(c.frame_rate_unlock); }},
        {"Fxaa", [b](const H& c) { return b(c.fxaa); }},
        {"CutsceneTracking", [b](const H& c) { return b(c.cutscene_tracking); }},
        {"MirrorsEnabled", [b](const H& c) { return b(c.mirrors_enabled); }},
        {"Widescreen", [b](const H& c) { return b(c.widescreen); }},
        {"PositionLocalSmoothing", [f](const H& c) { return f(c.position.local_smoothing); }},
        {"PositionRemoteSmoothing", [f](const H& c) { return f(c.position.remote_smoothing); }},
    };
}

std::vector<std::string> FieldRows(const HeadTrackingConfig& config) {
    std::vector<std::string> rows;
    for (const FieldRead& field : Fields()) rows.push_back(std::string(field.name) + "=" + field.render(config));
    return rows;
}

template <std::size_t... I>
ConfigTable<HeadTrackingConfig> TableOf(std::index_sequence<I...>) {
    return HeadTrackingConfigTable({schema::kConcepts[I].id...});
}

ConfigTable<HeadTrackingConfig> AllConceptsTable() { return TableOf(std::make_index_sequence<schema::kConceptCount>{}); }

const RenderHeader kHeader{"Fixture Game"};

const char* const kCases[] = {"apply-empty", "apply-position-off", "apply-values"};

// Fields no row binds, set before Apply so a test can see they are left alone.
HeadTrackingConfig Marked(HeadTrackingConfig config) {
    config.recenter_key_name = "F1";
    config.position.sensitivity_x = 2.0f;
    config.position.invert_y = true;
    return config;
}

bool MarksKept(const HeadTrackingConfig& config) {
    return config.recenter_key_name == "F1" && config.position.sensitivity_x == 2.0f && config.position.invert_y;
}

HeadTrackingConfig Applied(const ConfigTable<HeadTrackingConfig>& table, const std::string& bytes,
                           HeadTrackingConfig start, bool& clean) {
    const CanonicalIni doc = ParseCanonicalIni(bytes);
    const ApplyReport report = ApplyCanonical(doc, table, start);
    clean = doc.diagnostics.empty() && report.diagnostics.empty();
    return start;
}

void TestFixtures() {
    std::cout << "\n[head-tracking fixtures]\n";
    const ConfigTable<HeadTrackingConfig> table = AllConceptsTable();
    const std::vector<std::string> defaults = FieldRows(table.defaults());

    Check(RenderCanonical(table, table.defaults(), kHeader) == ReadBytes(Root() / "all-concepts.ini"),
          "the defaults with every concept render as all-concepts.ini");

    bool clean = false;
    const HeadTrackingConfig moved =
        Applied(table, ReadBytes(Root() / "apply-values" / "input.ini"), Marked(HeadTrackingConfig{}), clean);

    std::vector<bool> covered(defaults.size(), false);
    for (const char* name : kCases) {
        const fs::path dir = Root() / name;
        const std::vector<std::string> expected = ExpectedFields(dir / "expected.tsv");
        const std::string input = ReadBytes(dir / "input.ini");
        const std::string label = std::string(name) + ": ";

        const HeadTrackingConfig from_defaults = Applied(table, input, Marked(HeadTrackingConfig{}), clean);
        Check(clean, label + "reads with no diagnostic");
        Check(FieldRows(from_defaults) == expected, label + "applied onto the defaults gives expected.tsv");
        Check(MarksKept(from_defaults), label + "fields no row binds keep their values");

        const HeadTrackingConfig from_moved = Applied(table, input, moved, clean);
        Check(FieldRows(from_moved) == expected, label + "applied onto apply-values' result gives expected.tsv");
        Check(MarksKept(from_moved), label + "fields no row binds keep their values over apply-values' result");

        const std::string rendered = RenderCanonical(table, from_defaults, kHeader);
        const HeadTrackingConfig reread = Applied(table, rendered, HeadTrackingConfig{}, clean);
        Check(clean && FieldRows(reread) == expected && RenderCanonical(table, reread, kHeader) == rendered,
              label + "its render reads back as itself");

        if (expected.size() == defaults.size()) {
            for (std::size_t i = 0; i < expected.size(); ++i) covered[i] = covered[i] || expected[i] != defaults[i];
        }
        if (std::string(name) == "apply-empty") Check(expected == defaults, label + "expected.tsv is the defaults");
    }
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        Check(covered[i], "a case moves " + defaults[i].substr(0, defaults[i].find('=')) + " off its default");
    }
}

void TestFreshRender() {
    std::cout << "\n[the fresh file with every concept]\n";
    const ConfigTable<HeadTrackingConfig> table = AllConceptsTable();
    const std::string rendered = RenderCanonicalFresh(table, kHeader);
    Check(rendered == ReadBytes(Root() / "all-concepts-fresh.ini"),
          "the table with every concept passes the fresh render's gate and renders as all-concepts-fresh.ini");
    bool clean = false;
    const HeadTrackingConfig reread = Applied(table, rendered, HeadTrackingConfig{}, clean);
    Check(clean && FieldRows(reread) == FieldRows(table.defaults()), "the fresh file reads back as the defaults");
}

// Effective LocalSmoothing and RemoteSmoothing reach the position settings' copy, and CollisionChannel,
// which is not global, keeps the game's own default whatever the effective defaults hold and migrates
// as an Engine row: commented at that default, and as a value away from it. The C# twin is
// HeadTrackingConfigTableFixtures.RunEffectiveDefaults.
void TestEffectiveDefaults() {
    std::cout << "\n[effective defaults]\n";
    const ConfigTable<HeadTrackingConfig> table =
        HeadTrackingConfigTable({Concept::LocalSmoothing, Concept::RemoteSmoothing, Concept::CollisionChannel});
    HeadTrackingConfig effective = table.defaults();
    effective.local_smoothing = 0.25f;
    effective.remote_smoothing = 0.5f;
    effective.collision_channel = 2;
    const std::vector<Concept> from_defaults_ini{Concept::LocalSmoothing, Concept::RemoteSmoothing};
    HeadTrackingConfig config;
    const detail::EffectiveApplyResult result =
        detail::ApplyCanonicalEffective(ParseCanonicalIni(""), table, config, effective, from_defaults_ini);
    Check(config.local_smoothing == 0.25f && config.remote_smoothing == 0.5f && config.position.local_smoothing == 0.25f &&
              config.position.remote_smoothing == 0.5f,
          "the effective defaults reach every field, the position copy included");
    Check(config.collision_channel == 0, "CollisionChannel keeps the game's own default");
    Check(result.sources == std::vector<detail::ValueSource>{detail::ValueSource::kDefaultsIni,
                                                            detail::ValueSource::kDefaultsIni,
                                                            detail::ValueSource::kBuiltIn},
          "the smoothing rows' source is Defaults.ini and CollisionChannel's the table");

    HeadTrackingConfig values = table.defaults();
    values.local_smoothing = 0.25f;
    const std::string migrated = detail::RenderCanonicalMigration(table, values, effective, kHeader);
    Check(Contains(migrated, "\r\nLocalSmoothing=default\r\n") && Contains(migrated, "\r\nRemoteSmoothing=0.15\r\n") &&
              Contains(migrated, "\r\n; CollisionChannel=0\r\n"),
          "the migration render writes default, a value, and the Engine row commented at the game's default");
    values.collision_channel = 4;
    const std::string pinned = detail::RenderCanonicalMigration(table, values, effective, kHeader);
    Check(Contains(pinned, "\r\nCollisionChannel=4\r\n") && !Contains(pinned, "; CollisionChannel"),
          "and CollisionChannel away from it as a value");
    HeadTrackingConfig reread;
    const detail::EffectiveApplyResult back =
        detail::ApplyCanonicalEffective(ParseCanonicalIni(migrated), table, reread, effective, from_defaults_ini);
    Check(back.report.diagnostics.empty() && reread.local_smoothing == 0.25f && reread.remote_smoothing == 0.15f &&
              reread.collision_channel == 0,
          "the migrated file reads back as its values");
}

void TestEveryConceptBound() {
    std::cout << "\n[every canonical concept has a binding]\n";
    std::string error;
    try {
        AllConceptsTable();
    } catch (const std::exception& e) {
        error = e.what();
    }
    Check(error.empty(), "HeadTrackingConfigTable binds every canonical concept" + (error.empty() ? "" : ": " + error));
}

void TestHotkeyDefaults() {
    std::cout << "\n[hotkey defaults]\n";
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable(
        {Concept::ToggleKey, Concept::CycleTrackingModeKey, Concept::YawModeKey, Concept::TrueFreeLookKey,
         Concept::FirstPersonKey});
    const HeadTrackingConfig& d = table.defaults();
    Check(d.toggle_key_name == "End, Ctrl+Shift+Y" &&
              d.toggle_key_name == schema::ConceptTraits<Concept::ToggleKey>::kCanonicalDefault,
          "ToggleKey defaults to its canonical_default");
    Check(d.cycle_tracking_mode_key_name == "PageUp, Ctrl+Shift+G" &&
              d.cycle_tracking_mode_key_name ==
                  schema::ConceptTraits<Concept::CycleTrackingModeKey>::kCanonicalDefault,
          "CycleTrackingModeKey defaults to its canonical_default");
    Check(d.yaw_mode_key_name == "PageDown, Ctrl+Shift+H" &&
              d.yaw_mode_key_name == schema::ConceptTraits<Concept::YawModeKey>::kCanonicalDefault,
          "YawModeKey defaults to its canonical_default");
    Check(d.true_free_look_key_name == "Insert, Ctrl+Shift+U" &&
              d.true_free_look_key_name == schema::ConceptTraits<Concept::TrueFreeLookKey>::kCanonicalDefault,
          "TrueFreeLookKey defaults to its canonical_default");
    Check(d.first_person_key_name == "ScrollLock, Ctrl+Shift+B" &&
              d.first_person_key_name == schema::ConceptTraits<Concept::FirstPersonKey>::kCanonicalDefault,
          "FirstPersonKey defaults to its canonical_default");

    const HeadTrackingConfig flat;
    Check(flat.toggle_key_name == "End" && flat.cycle_tracking_mode_key_name.empty() &&
              flat.yaw_mode_key_name == "PageDown",
          "the flat reader's field defaults are single keys");
    Check(flat.true_free_look_key_name == schema::ConceptTraits<Concept::TrueFreeLookKey>::kCanonicalDefault,
          "true_free_look_key_name's initialiser is its canonical_default");
    Check(flat.first_person_key_name == schema::ConceptTraits<Concept::FirstPersonKey>::kCanonicalDefault,
          "first_person_key_name's initialiser is its canonical_default");

    const ConfigTable<HeadTrackingConfig> collision = HeadTrackingConfigTable({Concept::CollisionEnabled});
    Check(collision.defaults().collision_enabled &&
              std::string(schema::ConceptTraits<Concept::CollisionEnabled>::kCanonicalDefault) == "true",
          "CollisionEnabled defaults to its canonical_default, true");
    Check(!flat.collision_enabled, "and the flat reader's collision_enabled to false");
}

// The C# twin is HeadTrackingConfigTableTests.TheGlobalConceptsAreThe32TheSchemaNames.
void TestGlobalConcepts() {
    std::cout << "\n[the global concepts are the 32 the schema names]\n";
    const std::vector<std::string> expected{
        "UdpPort", "EnableOnStartup", "LocalSmoothing", "RemoteSmoothing", "Accela", "AccelaPlayers", "WorldSpaceYaw",
        "RotationEnabled", "DataFreshnessMs", "PositionEnabled", "TrueFreeLook", "FreeLookMarker",
        "StockSights", "PositionLimitX", "PositionLimitY", "PositionLimitYDown", "PositionLimitZ", "PositionLimitZBack",
        "CollisionEnabled", "CollisionReleaseSmoothing", "ToggleKey",
        "CycleTrackingModeKey", "YawModeKey", "TrueFreeLookKey", "FirstPersonKey", "LightMultiplier", "GameFov",
        "FrameRateUnlock", "Fxaa", "CutsceneTracking", "MirrorsEnabled", "Widescreen"};
    std::vector<std::string> global;
    std::vector<std::string> not_global;
    for (const schema::ConceptInfo& info : schema::kConcepts) (info.global ? global : not_global).push_back(info.name);
    Check(global == expected, "the global concepts are the 32 listed, in schema order");
    Check(not_global == std::vector<std::string>{"CollisionMargin", "CollisionChannel"},
          "CollisionMargin and CollisionChannel are the concepts that are not global");
}

// CollisionMargin and CollisionChannel keep the game's own default. A fresh file writes the margin as
// a value and comments CollisionChannel, an Engine row, at its default; any other value is written.
// The C# twin is
// HeadTrackingConfigTableTests.CollisionMarginAndChannelKeepTheGamesOwnDefaultAndChannelIsAnEngineRow.
void TestEngineCollisionRows() {
    std::cout << "\n[CollisionMargin and CollisionChannel keep the game's own default]\n";
    static_assert(!schema::ConceptTraits<Concept::CollisionMargin>::kGlobal &&
                  !schema::ConceptTraits<Concept::CollisionChannel>::kGlobal &&
                  schema::ConceptTraits<Concept::CollisionEnabled>::kGlobal);

    const ConfigTable<HeadTrackingConfig> table =
        HeadTrackingConfigTable({Concept::CollisionEnabled, Concept::CollisionMargin, Concept::CollisionChannel});
    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    Check(Contains(fresh, "\r\nCollisionEnabled=default\r\n") && Contains(fresh, "\r\nCollisionMargin=0.1\r\n") &&
              Contains(fresh, "\r\n; CollisionChannel=0\r\n"),
          "the fresh file holds CollisionEnabled=default, the game's CollisionMargin, and CollisionChannel commented "
          "at its default");
    HeadTrackingConfig pinned = table.defaults();
    pinned.collision_enabled = false;
    pinned.lean_clamp.skin = 10.0f;
    pinned.collision_channel = 3;
    std::string expected = fresh;
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
             {"CollisionEnabled=default", "CollisionEnabled=false"},
             {"CollisionMargin=0.1", "CollisionMargin=10.0"},
             {"; CollisionChannel=0", "CollisionChannel=3"}}) {
        expected.replace(expected.find(from), from.size(), to);
    }
    Check(RenderCanonical(table, pinned, kHeader) == expected, "values away from the defaults are written as values");
}

void TestTrueFreeLookSpellings() {
    std::cout << "\n[TrueFreeLook is read under its own spelling only]\n";
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::TrueFreeLook});
    HeadTrackingConfig config;
    const ApplyReport report =
        ApplyCanonical(ParseCanonicalIni("[Position]\r\ntrue_free_look=true\r\n"), table, config);
    Check(!config.true_free_look && report.diagnostics.size() == 1 &&
              report.diagnostics[0].kind == CanonicalDiagnosticKind::MisplacedKey,
          "a canonical file's true_free_look is misplaced and not read");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"TrueFreeLook", "true"}, {"true_free_look", "true"}, {"TrueFreeLookKey", "F8"},
                      {"FreeLookMarker", "true"}, {"StockSights", "true"}},
                     [&log](const std::string& line) { log.push_back(line); });
    Check(!flat.true_free_look && !flat.free_look_marker && !flat.stock_sights && flat.true_free_look_key_name == "Insert, Ctrl+Shift+U" &&
              log.empty(),
          "the flat reader reads none of the aim mode concepts");
}

// The C# twin is HeadTrackingConfigTableTests.TheFlatReaderDoesNotReadAccela.
void TestFlatReaderSkipsAccela() {
    std::cout << "\n[the flat reader does not read Accela or AccelaPlayers]\n";
    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"Accela", "0.2"}, {"accela", "0.3"}, {"AccelaPlayers", "2, 3"}, {"accela_players", "4"}},
                     [&log](const std::string& line) { log.push_back(line); });
    Check(flat.accela == 0.75f && flat.accela_players.empty() && log.empty(),
          "the flat reader leaves accela at 0.75 and accela_players empty, and says nothing");
}

// A mod with a first-person view names FirstPersonKey and reads the one global key list. The C#
// twin is HeadTrackingConfigTableTests.AModThatNamesFirstPersonKeyReadsItAndDefaultsToScrollLockAndCtrlShiftB.
void TestFirstPersonKey() {
    std::cout << "\n[FirstPersonKey reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::FirstPersonKey>::kGlobal &&
                  schema::ConceptTraits<Concept::FirstPersonKey>::kFamily == schema::ValueFamily::kHotkey);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::ToggleKey, Concept::FirstPersonKey});
    Check(table.defaults().first_person_key_name == "ScrollLock, Ctrl+Shift+B", "the table starts it at ScrollLock, Ctrl+Shift+B");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t hotkeys = fresh.find("\r\n[Hotkeys]\r\n");
    const std::size_t toggle = fresh.find("\r\nToggleKey=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; Switches the view between first person and the game's own camera, where the game has first person."
        "\r\nFirstPersonKey=default\r\n");
    Check(hotkeys != std::string::npos && toggle != std::string::npos && key != std::string::npos && hotkeys < toggle &&
              toggle < key,
          "the fresh file writes FirstPersonKey=default with its comment under [Hotkeys], after ToggleKey");

    HeadTrackingConfig config;
    ApplyReport report =
        ApplyCanonical(ParseCanonicalIni("[Hotkeys]\r\nFirstPersonKey=f7, ctrl+shift+b\r\n"), table, config);
    Check(config.first_person_key_name == "F7, Ctrl+Shift+B" && report.diagnostics.empty(),
          "FirstPersonKey=f7, ctrl+shift+b reads as F7, Ctrl+Shift+B with nothing said");

    config = HeadTrackingConfig{};
    config.first_person_key_name = "F1";
    report = ApplyCanonical(ParseCanonicalIni("[Hotkeys]\r\nFirstPersonKey=default\r\n"), table, config);
    Check(config.first_person_key_name == "ScrollLock, Ctrl+Shift+B" && report.diagnostics.empty(),
          "FirstPersonKey=default reads as the canonical_default");

    config = HeadTrackingConfig{};
    report = ApplyCanonical(ParseCanonicalIni("[Hotkeys]\r\nToggleFirstPersonKey=F7\r\n"), table, config);
    Check(config.first_person_key_name == "ScrollLock, Ctrl+Shift+B" && report.diagnostics.size() == 1 &&
              report.diagnostics[0].kind == CanonicalDiagnosticKind::MisplacedKey,
          "a canonical file's ToggleFirstPersonKey is an alias, misplaced and not read");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"FirstPersonKey", "F8"}, {"ToggleFirstPersonKey", "F9"}, {"first_person_toggle_key", "F10"}},
                     [&log](const std::string& line) { log.push_back(line); });
    Check(flat.first_person_key_name == "ScrollLock, Ctrl+Shift+B" && log.empty(),
          "the flat reader does not read FirstPersonKey under any spelling, and says nothing");
}

// GameFov reads as vertical degrees, 0 for the game's own, and refuses a value past 140 for its default. The C#
// twin is HeadTrackingConfigTableTests.GameFovReadsDegreesAndDefaultsToTheGamesOwn.
void TestGameFov() {
    std::cout << "\n[GameFov reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::GameFov>::kGlobal &&
                  schema::ConceptTraits<Concept::GameFov>::kFamily == schema::ValueFamily::kFloating);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::LightMultiplier, Concept::GameFov});
    Check(table.defaults().game_fov == 0.0f, "the table starts it at 0, the game's own");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t light = fresh.find("\r\n[Light]\r\n");
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t key = fresh.find(
        "\r\n; The game's field of view in vertical degrees; 60 is about 91 horizontal at 16:9."
        "\r\n; 0 keeps the game's own. Scopes and zoom keep their share of it.\r\nGameFov=default\r\n");
    Check(light != std::string::npos && view != std::string::npos && key != std::string::npos && light < view && view < key,
          "the fresh file writes GameFov=default with its comment under [View], after [Light]");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nGameFov=75.5\r\n"), table, config);
    Check(config.game_fov == 75.5f && report.diagnostics.empty(), "GameFov=75.5 reads as 75.5 with nothing said");

    config = HeadTrackingConfig{};
    config.game_fov = 60.0f;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nGameFov=141\r\n"), table, config);
    Check(config.game_fov == 0.0f && report.diagnostics.size() == 1, "GameFov=141 is refused with a diagnostic and the row takes its default, 0");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"GameFov", "90"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(flat.game_fov == 0.0f && log.empty(), "the flat reader does not read GameFov, and says nothing");
}

// FrameRateUnlock reads as a bool, true by default, and refuses a word that is not one for its default. The C#
// twin is HeadTrackingConfigTableTests.FrameRateUnlockReadsABoolAndDefaultsToUnlocked.
void TestFrameRateUnlock() {
    std::cout << "\n[FrameRateUnlock reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::FrameRateUnlock>::kGlobal &&
                  schema::ConceptTraits<Concept::FrameRateUnlock>::kFamily == schema::ValueFamily::kBool);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::GameFov, Concept::FrameRateUnlock});
    Check(table.defaults().frame_rate_unlock, "the table starts it at true, the game's limit lifted");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t fov = fresh.find("\r\nGameFov=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; true (the default): lifts the game's own frame-rate limit where the mod can, at the game's normal speed."
        "\r\n; Set it false if another mod already unlocks this game's frame rate.\r\nFrameRateUnlock=default\r\n");
    Check(view != std::string::npos && fov != std::string::npos && key != std::string::npos && view < fov && fov < key,
          "the fresh file writes FrameRateUnlock=default with its comment under [View], after GameFov");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nFrameRateUnlock=false\r\n"), table, config);
    Check(!config.frame_rate_unlock && report.diagnostics.empty(), "FrameRateUnlock=false reads as false with nothing said");

    config = HeadTrackingConfig{};
    config.frame_rate_unlock = false;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nFrameRateUnlock=maybe\r\n"), table, config);
    Check(config.frame_rate_unlock && report.diagnostics.size() == 1,
          "FrameRateUnlock=maybe is refused with a diagnostic and the row takes its default, true");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"FrameRateUnlock", "false"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(flat.frame_rate_unlock && log.empty(), "the flat reader does not read FrameRateUnlock, and says nothing");
}

// Fxaa reads as a bool, true by default, and refuses a word that is not one for its default. The C#
// twin is HeadTrackingConfigTableTests.FxaaReadsABoolAndDefaultsToSmoothed.
void TestFxaa() {
    std::cout << "\n[Fxaa reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::Fxaa>::kGlobal &&
                  schema::ConceptTraits<Concept::Fxaa>::kFamily == schema::ValueFamily::kBool);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::FrameRateUnlock, Concept::Fxaa});
    Check(table.defaults().fxaa, "the table starts it at true, the edges smoothed");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t unlock = fresh.find("\r\nFrameRateUnlock=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; true (the default): smooths the jagged edges of the game's 3D with FXAA where the mod can."
        "\r\n; It softens fine detail a little; set it false if the game already has anti-aliasing on.\r\nFxaa=default\r\n");
    Check(view != std::string::npos && unlock != std::string::npos && key != std::string::npos && view < unlock && unlock < key,
          "the fresh file writes Fxaa=default with its comment under [View], after FrameRateUnlock");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nFxaa=false\r\n"), table, config);
    Check(!config.fxaa && report.diagnostics.empty(), "Fxaa=false reads as false with nothing said");

    config = HeadTrackingConfig{};
    config.fxaa = false;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nFxaa=maybe\r\n"), table, config);
    Check(config.fxaa && report.diagnostics.size() == 1, "Fxaa=maybe is refused with a diagnostic and the row takes its default, true");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"Fxaa", "false"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(flat.fxaa && log.empty(), "the flat reader does not read Fxaa, and says nothing");
}

// CutsceneTracking reads as a bool, false by default, and refuses a word that is not one for its
// default. The C# twin is HeadTrackingConfigTableTests.CutsceneTrackingReadsABoolAndDefaultsToHeldInCutscenes.
void TestCutsceneTracking() {
    std::cout << "\n[CutsceneTracking reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::CutsceneTracking>::kGlobal &&
                  schema::ConceptTraits<Concept::CutsceneTracking>::kFamily == schema::ValueFamily::kBool);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::Fxaa, Concept::CutsceneTracking});
    Check(!table.defaults().cutscene_tracking, "the table starts it at false, the pose held off in cutscenes");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t fxaa = fresh.find("\r\nFxaa=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; true: head tracking stays on in the game's cutscenes, where the mod can tell them apart."
        "\r\n; false holds the view at centre while one plays.\r\nCutsceneTracking=default\r\n");
    Check(view != std::string::npos && fxaa != std::string::npos && key != std::string::npos && view < fxaa && fxaa < key,
          "the fresh file writes CutsceneTracking=default with its comment under [View], after Fxaa");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nCutsceneTracking=true\r\n"), table, config);
    Check(config.cutscene_tracking && report.diagnostics.empty(), "CutsceneTracking=true reads as true with nothing said");

    config = HeadTrackingConfig{};
    config.cutscene_tracking = true;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nCutsceneTracking=maybe\r\n"), table, config);
    Check(!config.cutscene_tracking && report.diagnostics.size() == 1,
          "CutsceneTracking=maybe is refused with a diagnostic and the row takes its default, false");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"CutsceneTracking", "true"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(!flat.cutscene_tracking && log.empty(), "the flat reader does not read CutsceneTracking, and says nothing");
}

// MirrorsEnabled reads as a bool, true by default, and refuses a word that is not one for its
// default. The C# twin is HeadTrackingConfigTableTests.MirrorsEnabledReadsABoolAndDefaultsToDrawnFromTheHead.
void TestMirrorsEnabled() {
    std::cout << "\n[MirrorsEnabled reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::MirrorsEnabled>::kGlobal &&
                  schema::ConceptTraits<Concept::MirrorsEnabled>::kFamily == schema::ValueFamily::kBool);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::CutsceneTracking, Concept::MirrorsEnabled});
    Check(table.defaults().mirrors_enabled, "the table starts it at true, the mirrors drawn from the head");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t cutscene = fresh.find("\r\nCutsceneTracking=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; true (the default): the side mirrors show what is behind from where your head is, where the mod can draw them."
        "\r\n; Each mirror in view costs another pass over the scene; set it false to leave the mirrors as the game draws them."
        " Read when the game starts.\r\nMirrorsEnabled=default\r\n");
    Check(view != std::string::npos && cutscene != std::string::npos && key != std::string::npos && view < cutscene &&
              cutscene < key,
          "the fresh file writes MirrorsEnabled=default with its comment under [View], after CutsceneTracking");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nMirrorsEnabled=false\r\n"), table, config);
    Check(!config.mirrors_enabled && report.diagnostics.empty(), "MirrorsEnabled=false reads as false with nothing said");

    config = HeadTrackingConfig{};
    config.mirrors_enabled = false;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nMirrorsEnabled=maybe\r\n"), table, config);
    Check(config.mirrors_enabled && report.diagnostics.size() == 1,
          "MirrorsEnabled=maybe is refused with a diagnostic and the row takes its default, true");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"MirrorsEnabled", "false"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(flat.mirrors_enabled && log.empty(), "the flat reader does not read MirrorsEnabled, and says nothing");
}

// Widescreen reads as a bool, true by default, and refuses a word that is not one for its
// default. The C# twin is HeadTrackingConfigTableTests.WidescreenReadsABoolAndDefaultsToFillingTheScreen.
void TestWidescreen() {
    std::cout << "\n[Widescreen reads and defaults in a mod that names it]\n";
    static_assert(schema::ConceptTraits<Concept::Widescreen>::kGlobal &&
                  schema::ConceptTraits<Concept::Widescreen>::kFamily == schema::ValueFamily::kBool);
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::MirrorsEnabled, Concept::Widescreen});
    Check(table.defaults().widescreen, "the table starts it at true, a wide screen filled");

    const std::string fresh = RenderCanonicalFresh(table, kHeader);
    const std::size_t view = fresh.find("\r\n[View]\r\n");
    const std::size_t mirrors = fresh.find("\r\nMirrorsEnabled=default\r\n");
    const std::size_t key = fresh.find(
        "\r\n; true (the default): a wide screen shows more of the scene at the sides, not black bars or a stretched picture,"
        " where the mod can; set it false to keep the game's own picture.\r\nWidescreen=default\r\n");
    Check(view != std::string::npos && mirrors != std::string::npos && key != std::string::npos && view < mirrors &&
              mirrors < key,
          "the fresh file writes Widescreen=default with its comment under [View], after MirrorsEnabled");

    HeadTrackingConfig config;
    ApplyReport report = ApplyCanonical(ParseCanonicalIni("[View]\r\nWidescreen=false\r\n"), table, config);
    Check(!config.widescreen && report.diagnostics.empty(), "Widescreen=false reads as false with nothing said");

    config = HeadTrackingConfig{};
    config.widescreen = false;
    report = ApplyCanonical(ParseCanonicalIni("[View]\r\nWidescreen=maybe\r\n"), table, config);
    Check(config.widescreen && report.diagnostics.size() == 1,
          "Widescreen=maybe is refused with a diagnostic and the row takes its default, true");

    HeadTrackingConfig flat;
    std::vector<std::string> log;
    flat.ApplyValues({{"Widescreen", "false"}}, [&log](const std::string& line) { log.push_back(line); });
    Check(flat.widescreen && log.empty(), "the flat reader does not read Widescreen, and says nothing");
}

void TestArguments() {
    std::cout << "\n[arguments]\n";
    Check(Contains(Thrown([] { HeadTrackingConfigTable({}); }), "needs the concepts"), "an empty list throws");
    Check(Contains(Thrown([] { HeadTrackingConfigTable({Concept::UdpPort, Concept::ToggleKey, Concept::UdpPort}); }),
                   "names UdpPort twice"),
          "a concept named twice throws");
    Check(Contains(Thrown([] { HeadTrackingConfigTable({static_cast<Concept>(schema::kConceptCount)}); }),
                   "is not a canonical concept"),
          "a value that is no concept throws");
}

void TestOnlyNamedConcepts() {
    std::cout << "\n[only the named concepts]\n";
    const ConfigTable<HeadTrackingConfig> table = HeadTrackingConfigTable({Concept::UdpPort, Concept::EnableOnStartup});
    const std::string rendered = RenderCanonical(table, table.defaults(), kHeader);
    Check(Contains(rendered, "\r\n[Network]\r\n") && Contains(rendered, "\r\n[General]\r\n") &&
              !Contains(rendered, "[Hotkeys]") && !Contains(rendered, "[Light]") &&
              !Contains(rendered, "Hotkeys are key names"),
          "a table of two concepts writes only their sections");

    const std::string file = "[Light]\r\nLightMultiplier=2.0\r\n";
    HeadTrackingConfig config;
    const ApplyReport report = ApplyCanonical(ParseCanonicalIni(file), table, config);
    Check(config.light.multiplier == 1.5f && report.diagnostics.size() == 1 &&
              report.diagnostics[0].kind == CanonicalDiagnosticKind::UnknownSection,
          "a concept the game does not name is not read");
}

struct ModConfig : HeadTrackingConfig {
    bool debug_camera = false;
};

void TestDerivedConfig() {
    std::cout << "\n[a Config derived from HeadTrackingConfig]\n";
    ConfigTable<ModConfig> table = HeadTrackingConfigTable<ModConfig>({Concept::UdpPort, Concept::ToggleKey});
    table.Local("Debug", "DebugCamera", &ModConfig::debug_camera, BoolCodec(), "true: log the camera once a second.");
    Check(table.defaults().toggle_key_name == "End, Ctrl+Shift+Y", "the derived defaults carry the hotkey list");

    ModConfig config;
    const CanonicalIni doc = ParseCanonicalIni("[Network]\r\nUdpPort=5000\r\n[Debug]\r\nDebugCamera=true\r\n");
    const ApplyReport report = ApplyCanonical(doc, table, config);
    Check(report.diagnostics.empty() && config.udp_port == 5000 && config.debug_camera &&
              config.toggle_key_name == "End, Ctrl+Shift+Y",
          "core's rows and the game's local row read into one config");
    Check(Contains(RenderCanonical(table, config, kHeader), "\r\n[Debug]\r\n; true: log the camera once a second.\r\n"
                                                            "DebugCamera=true\r\n"),
          "the local row renders after core's sections");
}

}  // namespace

int RunHeadTrackingConfigTableTests() {
    std::cout << "\n=== HeadTrackingConfigTable ===\n";
    g_failures = 0;
    try {
        TestEveryConceptBound();
        TestFixtures();
        TestFreshRender();
        TestEffectiveDefaults();
        TestHotkeyDefaults();
        TestGlobalConcepts();
        TestEngineCollisionRows();
        TestTrueFreeLookSpellings();
        TestFlatReaderSkipsAccela();
        TestFirstPersonKey();
        TestGameFov();
        TestFrameRateUnlock();
        TestFxaa();
        TestCutsceneTracking();
        TestMirrorsEnabled();
        TestWidescreen();
        TestArguments();
        TestOnlyNamedConcepts();
        TestDerivedConfig();
    } catch (const std::exception& e) {
        std::cout << "  [FAIL] threw: " << e.what() << "\n";
        ++g_failures;
    }
    return g_failures;
}
