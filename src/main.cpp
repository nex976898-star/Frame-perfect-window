#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <cstdint>
#include <algorithm>
#include <iomanip>
#include <limits>
#include <map>
#include <iterator>

using namespace geode::prelude;

// ============================================================
// FRAMEPERFECT ALPHA - V3 CORE
// Recording + CSV + GDR2 import + timing analysis
// This mod analyzes inputs. It does NOT implement CBF physics.
// ============================================================

struct RecordedInput {
    uint64_t frame = 0;
    int button = 1;
    bool down = false;
    bool player1 = true;
};

enum class AnalysisMode { FAST, NORMAL, PERFECT };
enum class TimingGrade { PERFECT, VERY_GOOD, GOOD, DIFFICULT };

static std::vector<RecordedInput> g_inputs;
static bool g_recordRequested = false;
static bool g_recording = false;
static uint64_t g_frame = 0;
static AnalysisMode g_mode = AnalysisMode::NORMAL;
static std::string g_importInfo;

static const char* modeName() {
    switch (g_mode) {
        case AnalysisMode::FAST: return "FAST";
        case AnalysisMode::NORMAL: return "NORMAL";
        case AnalysisMode::PERFECT: return "PERFECT";
    }
    return "NORMAL";
}

static void changeMode() {
    switch (g_mode) {
        case AnalysisMode::FAST: g_mode = AnalysisMode::NORMAL; break;
        case AnalysisMode::NORMAL: g_mode = AnalysisMode::PERFECT; break;
        case AnalysisMode::PERFECT: g_mode = AnalysisMode::FAST; break;
    }
}

static std::string savePath(const char* name) {
    return (Mod::get()->getSaveDir() / name).string();
}

static bool saveRecording() {
    std::ofstream file(savePath("recording.csv"), std::ios::out | std::ios::trunc);
    if (!file.is_open()) return false;
    file << "frame,button,action,player\n";
    for (const auto& e : g_inputs) {
        file << e.frame << ',' << e.button << ','
             << (e.down ? "DOWN" : "UP") << ','
             << (e.player1 ? 1 : 2) << '\n';
    }
    file.flush();
    return file.good();
}

static bool loadCSV(const std::string& path, std::vector<RecordedInput>& output) {
    std::ifstream file(path);
    if (!file.is_open()) return false;
    std::string line;
    if (!std::getline(file, line)) return false;
    std::vector<RecordedInput> temp;
    while (std::getline(file, line)) {
        std::stringstream ss(line);
        std::string f, b, a, p;
        if (!std::getline(ss, f, ',') || !std::getline(ss, b, ',') ||
            !std::getline(ss, a, ',') || !std::getline(ss, p)) continue;
        try {
            RecordedInput e;
            e.frame = std::stoull(f);
            e.button = std::stoi(b);
            e.down = (a == "DOWN");
            e.player1 = (std::stoi(p) == 1);
            temp.push_back(e);
        } catch (...) { continue; }
    }
    if (temp.empty()) return false;
    std::stable_sort(temp.begin(), temp.end(), [](const auto& a, const auto& b) {
        return a.frame < b.frame;
    });
    output = std::move(temp);
    return true;
}

// ------------------------ GDR2 binary reader ------------------------
// GDR v2 layout: header, metadata, deaths, P1/P2 input streams.
// The parser safely skips unknown replay/input extension payloads.

class GDRReader {
    std::vector<uint8_t> m_data;
    size_t m_pos = 0;
public:
    explicit GDRReader(std::vector<uint8_t> data) : m_data(std::move(data)) {}

    bool readByte(uint8_t& out) {
        if (m_pos >= m_data.size()) return false;
        out = m_data[m_pos++];
        return true;
    }

    bool readVarint(uint64_t& out) {
        out = 0;
        unsigned shift = 0;
        for (int i = 0; i < 10; ++i) {
            uint8_t byte;
            if (!readByte(byte)) return false;
            if (shift == 63 && (byte & 0x7e)) return false;
            out |= uint64_t(byte & 0x7f) << shift;
            if (!(byte & 0x80)) return true;
            shift += 7;
        }
        return false;
    }

    bool readCString(std::string& out) {
        out.clear();
        while (m_pos < m_data.size()) {
            uint8_t c = m_data[m_pos++];
            if (c == 0) return true;
            if (out.size() >= 1024 * 1024) return false;
            out.push_back(static_cast<char>(c));
        }
        return false;
    }

    bool skip(uint64_t amount) {
        if (amount > m_data.size() - m_pos) return false;
        m_pos += static_cast<size_t>(amount);
        return true;
    }

    bool readBool(bool& out) {
        uint8_t b;
        if (!readByte(b)) return false;
        if (b > 1) return false;
        out = b != 0;
        return true;
    }

    // GDR2 input packing is special: the first byte uses bit 0 as
    // continuation, bit 1 as DOWN, and the remaining high bits as delta.
    // Continuation bytes then use ordinary 7-bit LEB128 chunks.
    bool readPackedInput(bool platformer, uint64_t& delta, bool& down, int& button) {
        uint8_t first;
        if (!readByte(first)) return false;
        down = (first & 0x02) != 0;
        unsigned initialBits = platformer ? 4u : 6u;
        unsigned shift = initialBits;
        delta = platformer ? uint64_t(first >> 4) : uint64_t(first >> 2);
        button = platformer ? int((first >> 2) & 0x03) : 1;
        bool more = (first & 0x01) != 0;
        for (int i = 0; more && i < 9; ++i) {
            uint8_t next;
            if (!readByte(next) || shift >= 64) return false;
            uint64_t chunk = uint64_t(next & 0x7f);
            if (chunk > (UINT64_MAX >> shift)) return false;
            delta |= chunk << shift;
            more = (next & 0x80) != 0;
            shift += 7;
        }
        return !more;
    }

    bool import(std::vector<RecordedInput>& output, std::string& details) {
        uint8_t magic[3];
        if (!readByte(magic[0]) || !readByte(magic[1]) || !readByte(magic[2]))
            return fail(details, "File too short.");
        if (magic[0] != 'G' || magic[1] != 'D' || magic[2] != 'R')
            return fail(details, "Invalid GDR signature.");

        uint64_t version = 0;
        if (!readVarint(version) || version != 2)
            return fail(details, "Unsupported GDR version (expected version 2).");

        std::string inputTag, author, description, botName, levelName;
        if (!readCString(inputTag) || !readCString(author) || !readCString(description))
            return fail(details, "Invalid GDR2 header/metadata strings.");

        uint64_t duration, gameVersion, tps, seed, coins;
        bool ldm, platformer;
        if (!readVarint(duration) || !readVarint(gameVersion) || !readVarint(tps) ||
            !readVarint(seed) || !readVarint(coins) || !readBool(ldm) ||
            !readBool(platformer) || !readCString(botName))
            return fail(details, "Invalid GDR2 metadata.");

        uint64_t botVersion, levelID, extensionSize;
        if (!readVarint(botVersion) || !readVarint(levelID) || !readCString(levelName) ||
            !readVarint(extensionSize) || !skip(extensionSize))
            return fail(details, "Invalid GDR2 extension metadata.");

        uint64_t deathCount;
        if (!readVarint(deathCount) || deathCount > 10000000)
            return fail(details, "Invalid death-frame section.");
        uint64_t deathFrame = 0;
        for (uint64_t i = 0; i < deathCount; ++i) {
            uint64_t delta;
            if (!readVarint(delta) || delta > UINT64_MAX - deathFrame)
                return fail(details, "Corrupt death-frame data.");
            deathFrame += delta;
        }

        uint64_t inputCount, p1Count;
        if (!readVarint(inputCount) || !readVarint(p1Count) ||
            inputCount > 10000000 || p1Count > inputCount)
            return fail(details, "Invalid input counts.");

        std::vector<RecordedInput> parsed;
        parsed.reserve(static_cast<size_t>(inputCount));
        uint64_t frameP1 = 0, frameP2 = 0;

        for (uint64_t i = 0; i < inputCount; ++i) {
            uint64_t delta = 0;
            bool down = false;
            int button = 1;
            if (!readPackedInput(platformer, delta, down, button))
                return fail(details, "Truncated or invalid packed GDR2 input.");
            bool p1 = i < p1Count;
            uint64_t& currentFrame = p1 ? frameP1 : frameP2;
            if (delta > UINT64_MAX - currentFrame)
                return fail(details, "GDR2 frame counter overflow.");
            currentFrame += delta;

            // Unknown input tags may carry per-input extension blocks.
            if (!inputTag.empty()) {
                uint64_t inputExtSize;
                if (!readVarint(inputExtSize) || !skip(inputExtSize))
                    return fail(details, "Invalid per-input extension.");
            }

            if (button == 0) button = 1; // fallback for unknown/empty platformer button id
            parsed.push_back({ currentFrame, button, down, p1 });
        }

        std::stable_sort(parsed.begin(), parsed.end(), [](const auto& a, const auto& b) {
            return a.frame < b.frame;
        });
        output = std::move(parsed);

        std::ostringstream info;
        info << "GDR2 IMPORTED\n\n";
        info << "AUTHOR: " << author << "\n";
        info << "BOT: " << botName << "\n";
        info << "LEVEL: " << levelName << "\n";
        info << "LEVEL ID: " << levelID << "\n";
        info << "GAME VERSION: " << gameVersion << "\n";
        info << "TPS: " << tps << "\n";
        info << "DURATION: " << duration << " frames\n";
        info << "PLATFORMER: " << (platformer ? "YES" : "NO") << "\n";
        info << "INPUTS: " << inputCount << "\n";
        info << "P1 INPUTS: " << p1Count << "\n";
        info << "DEATHS: " << deathCount << "\n";
        info << "\nImported for analysis only.";
        details = info.str();
        return true;
    }

private:
    static bool fail(std::string& out, const char* why) {
        out = std::string("GDR2 IMPORT FAILED\n\n") + why;
        return false;
    }
};

static bool importGDR2FromSaveFolder(std::string& details) {
    std::ifstream file(savePath("import.gdr2"), std::ios::binary);
    if (!file.is_open()) {
        details = "Could not find import.gdr2.\n\nCopy your Eclipse .gdr2 file into the FramePerfect save folder and rename it import.gdr2.";
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    if (bytes.empty() || bytes.size() > 64 * 1024 * 1024) {
        details = "File is empty or larger than 64 MB.";
        return false;
    }
    GDRReader reader(std::move(bytes));
    std::vector<RecordedInput> imported;
    if (!reader.import(imported, details)) return false;
    if (imported.empty()) {
        details = "GDR2 parsed, but it contains no input events.";
        return false;
    }
    g_inputs = std::move(imported);
    g_recording = false;
    g_recordRequested = false;
    g_importInfo = details;
    return true;
}

// ------------------------ Analysis ------------------------

static size_t countPresses() {
    return static_cast<size_t>(std::count_if(g_inputs.begin(), g_inputs.end(),
        [](const auto& e) { return e.down; }));
}
static size_t countReleases() { return g_inputs.size() - countPresses(); }

struct InputInterval {
    uint64_t frame = 0;
    uint64_t gap = 0;
    int button = 1;
    bool player1 = true;
};

static std::vector<InputInterval> getIntervals() {
    std::vector<RecordedInput> presses;
    for (const auto& e : g_inputs) if (e.down) presses.push_back(e);
    std::stable_sort(presses.begin(), presses.end(), [](const auto& a, const auto& b) {
        return a.frame < b.frame;
    });

    // Track last press independently for each player/button stream.
    std::map<std::pair<int, bool>, uint64_t> previous;
    std::vector<InputInterval> result;
    for (const auto& e : presses) {
        auto key = std::make_pair(e.button, e.player1);
        auto it = previous.find(key);
        if (it != previous.end() && e.frame > it->second) {
            result.push_back({e.frame, e.frame - it->second, e.button, e.player1});
        }
        previous[key] = e.frame;
    }
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.frame < b.frame;
    });
    return result;
}

static TimingGrade classifyGap(uint64_t gap) {
    if (gap == 1) return TimingGrade::PERFECT;
    if (g_mode == AnalysisMode::FAST) {
        if (gap <= 3) return TimingGrade::VERY_GOOD;
        if (gap <= 6) return TimingGrade::GOOD;
    } else if (g_mode == AnalysisMode::NORMAL) {
        if (gap <= 2) return TimingGrade::VERY_GOOD;
        if (gap <= 5) return TimingGrade::GOOD;
    } else {
        if (gap <= 2) return TimingGrade::VERY_GOOD;
        if (gap <= 3) return TimingGrade::GOOD;
    }
    return TimingGrade::DIFFICULT;
}

static const char* gradeName(TimingGrade g) {
    switch (g) {
        case TimingGrade::PERFECT: return "1-FRAME";
        case TimingGrade::VERY_GOOD: return "VERY GOOD";
        case TimingGrade::GOOD: return "GOOD";
        case TimingGrade::DIFFICULT: return "DIFFICULT";
    }
    return "UNKNOWN";
}

static std::string createAnalysisReport() {
    auto intervals = getIntervals();
    std::ostringstream out;
    out << "FRAMEPERFECT ANALYSIS\n\nMODE: " << modeName() << "\n";
    out << "TOTAL EVENTS: " << g_inputs.size() << "\nPRESSES: " << countPresses()
        << "\nRELEASES: " << countReleases() << "\nINTERVALS: " << intervals.size() << "\n\n";
    if (intervals.empty()) return out.str() + "Not enough matching input events.";

    uint64_t minimum = std::numeric_limits<uint64_t>::max(), maximum = 0;
    long double total = 0;
    uint64_t oneFrame = 0, difficult = 0;
    uint64_t histogram[21] = {};
    for (const auto& e : intervals) {
        minimum = std::min(minimum, e.gap);
        maximum = std::max(maximum, e.gap);
        total += e.gap;
        if (e.gap == 1) ++oneFrame;
        if (classifyGap(e.gap) == TimingGrade::DIFFICULT) ++difficult;
        if (e.gap <= 20) ++histogram[e.gap];
    }
    out << "MINIMUM: " << minimum << " frames\nMAXIMUM: " << maximum << " frames\n";
    out << std::fixed << std::setprecision(2) << "AVERAGE: "
        << static_cast<double>(total / intervals.size()) << " frames\n\n";
    out << "1-FRAME WINDOWS: " << oneFrame << "\nDIFFICULT WINDOWS: " << difficult << "\n\nFRAME DISTRIBUTION\n";
    for (int i = 1; i <= 20; ++i) if (histogram[i]) out << i << "F: " << histogram[i] << "\n";
    out << "\nNOTE: these are gaps between recorded presses. They do not measure physical CBF timing.";
    return out.str();
}

static std::string createFrameInspector() {
    auto intervals = getIntervals();
    std::ostringstream out;
    out << "FRAME INSPECTOR\n\nMODE: " << modeName() << "\n";
    if (intervals.empty()) return out.str() + "No timing data available.";
    size_t start = intervals.size() > 30 ? intervals.size() - 30 : 0;
    for (size_t i = start; i < intervals.size(); ++i) {
        const auto& e = intervals[i];
        const char* marker = e.gap == 1 ? "[PERFECT]" :
            (classifyGap(e.gap) == TimingGrade::VERY_GOOD ? "[GREEN]" :
            (classifyGap(e.gap) == TimingGrade::GOOD ? "[YELLOW]" : "[RED]"));
        out << marker << "  #" << (i + 1) << "  FRAME " << e.frame
            << "  WINDOW " << e.gap << "F  " << gradeName(classifyGap(e.gap)) << "\n";
    }
    out << "\nMarkers are textual in this build; no in-level overlay is drawn.";
    return out.str();
}

static std::string createDifficultClicks() {
    auto intervals = getIntervals();
    std::ostringstream out;
    out << "DIFFICULT CLICKS\n\n";
    size_t found = 0;
    for (size_t i = 0; i < intervals.size(); ++i) {
        const auto& e = intervals[i];
        if (classifyGap(e.gap) != TimingGrade::DIFFICULT) continue;
        out << "CLICK #" << (i + 1) << "\nFRAME: " << e.frame << "\nGAP: " << e.gap << " frames\n\n";
        if (++found >= 20) break;
    }
    if (!found) out << "No difficult intervals found.";
    return out.str();
}

static std::string createShowcase() {
    auto intervals = getIntervals();
    std::ostringstream out;
    out << "FRAMEPERFECT SHOWCASE\nMODE: " << modeName() << "\n\n";
    if (intervals.empty()) return out.str() + "Record or import a replay first.";
    size_t start = intervals.size() > 15 ? intervals.size() - 15 : 0;
    for (size_t i = start; i < intervals.size(); ++i) {
        const auto& e = intervals[i];
        const char* symbol = e.gap == 1 ? "●" :
            (classifyGap(e.gap) == TimingGrade::VERY_GOOD ? "🟢" :
            (classifyGap(e.gap) == TimingGrade::GOOD ? "🟡" : "🔴"));
        out << symbol << " CLICK " << (i + 1) << " | FRAME " << e.frame
            << " | WINDOW " << e.gap << "F | " << gradeName(classifyGap(e.gap)) << "\n";
    }
    out << "\nEND OF SHOWCASE";
    return out.str();
}

static std::string savedRecordingInfo() {
    std::vector<RecordedInput> saved;
    if (!loadCSV(savePath("recording.csv"), saved)) return "No valid saved CSV recording found.";
    std::ostringstream out;
    out << "SAVED RECORDING\n\nEVENTS: " << saved.size()
        << "\nFIRST FRAME: " << saved.front().frame
        << "\nLAST FRAME: " << saved.back().frame
        << "\n\nFILE: recording.csv";
    return out.str();
}

// ------------------------ Popup ------------------------

class FramePerfectPopup : public Popup {
protected:
    CCLabelBMFont* m_modeLabel = nullptr;
    CCLabelBMFont* m_statusLabel = nullptr;

    bool init() {
        if (!Popup::init(360.f, 340.f)) return false;
        this->setTitle("FramePerfect Alpha");

        auto title = CCLabelBMFont::create("FRAMEPERFECT ANALYZER", "bigFont.fnt");
        title->setScale(0.43f);
        title->setPosition({180.f, 294.f});
        m_mainLayer->addChild(title);

        m_modeLabel = CCLabelBMFont::create("MODE: NORMAL", "bigFont.fnt");
        m_modeLabel->setScale(0.42f);
        m_modeLabel->setPosition({180.f, 268.f});
        m_mainLayer->addChild(m_modeLabel);

        m_statusLabel = CCLabelBMFont::create("READY", "goldFont.fnt");
        m_statusLabel->setScale(0.36f);
        m_statusLabel->setPosition({180.f, 18.f});
        m_mainLayer->addChild(m_statusLabel);

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_mainLayer->addChild(menu);

        addButton(menu, "RECORD", 92.f, 220.f, menu_selector(FramePerfectPopup::onRecord), {181,47,56,255});
        addButton(menu, "SAVE CSV", 92.f, 178.f, menu_selector(FramePerfectPopup::onSave), {38,138,84,255});
        addButton(menu, "RECORDINGS", 92.f, 136.f, menu_selector(FramePerfectPopup::onRecordings), {39,119,199,255});
        addButton(menu, "IMPORT GDR2", 92.f, 94.f, menu_selector(FramePerfectPopup::onImport), {110,80,180,255});
        addButton(menu, "MODE", 92.f, 52.f, menu_selector(FramePerfectPopup::onMode), {120,60,181,255});

        addButton(menu, "ANALYZE", 268.f, 220.f, menu_selector(FramePerfectPopup::onAnalyze), {192,91,36,255});
        addButton(menu, "INSPECTOR", 268.f, 178.f, menu_selector(FramePerfectPopup::onInspector), {34,112,175,255});
        addButton(menu, "DIFFICULT", 268.f, 136.f, menu_selector(FramePerfectPopup::onDifficult), {170,65,75,255});
        addButton(menu, "SHOWCASE", 268.f, 94.f, menu_selector(FramePerfectPopup::onShowcase), {22,141,145,255});
        return true;
    }

    void addButton(CCMenu* menu, const char* text, float x, float y,
                   SEL_MenuHandler callback, ccColor4B color) {
        auto bg = CCLayerColor::create(color, 142.f, 31.f);
        auto label = CCLabelBMFont::create(text, "bigFont.fnt");
        label->setScale(0.34f);
        label->setPosition({71.f, 15.5f});
        label->setColor({255,255,255});
        bg->addChild(label);
        auto item = CCMenuItemSpriteExtra::create(bg, this, callback);
        item->setPosition({x, y});
        menu->addChild(item);
    }

    void showStatus(const char* text) { if (m_statusLabel) m_statusLabel->setString(text); }
    void showMessage(const std::string& message) {
        FLAlertLayer::create("FramePerfect Alpha", message, "OK")->show();
    }

public:
    static FramePerfectPopup* create() {
        auto ret = new FramePerfectPopup();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }

    void onRecord(CCObject*) {
        if (g_recording) {
            g_recording = false; g_recordRequested = false;
            showStatus("RECORDING STOPPED"); return;
        }
        if (g_recordRequested) {
            g_recordRequested = false; showStatus("RECORD CANCELLED"); return;
        }
        g_inputs.clear(); g_frame = 0; g_recordRequested = true;
        showStatus("WAITING FOR LEVEL");
    }

    void onSave(CCObject*) {
        g_recordRequested = false; g_recording = false;
        if (g_inputs.empty()) { showStatus("NO INPUTS"); showMessage("No recording data. Record or import a replay first."); return; }
        if (saveRecording()) { showStatus("SAVED"); showMessage("Saved recording.csv in the FramePerfect save folder."); }
        else { showStatus("SAVE FAILED"); showMessage("Could not save recording.csv."); }
    }

    void onRecordings(CCObject*) { showMessage(savedRecordingInfo()); showStatus("RECORDINGS"); }

    void onImport(CCObject*) {
        std::string details;
        if (importGDR2FromSaveFolder(details)) {
            showStatus("GDR2 IMPORTED");
            showMessage(details + "\n\nYou can now analyze or save it as CSV.");
        } else {
            showStatus("IMPORT FAILED");
            showMessage(details);
        }
    }

    void onMode(CCObject*) {
        changeMode();
        std::string label = std::string("MODE: ") + modeName();
        m_modeLabel->setString(label.c_str());
        showStatus("MODE CHANGED");
    }
    void onAnalyze(CCObject*) { if (g_inputs.empty()) { showStatus("NO DATA"); return; } showMessage(createAnalysisReport()); showStatus("ANALYSIS COMPLETE"); }
    void onInspector(CCObject*) { if (g_inputs.empty()) { showStatus("NO DATA"); return; } showMessage(createFrameInspector()); showStatus("INSPECTOR OPENED"); }
    void onDifficult(CCObject*) { if (g_inputs.empty()) { showStatus("NO DATA"); return; } showMessage(createDifficultClicks()); showStatus("DIFFICULT CLICKS"); }
    void onShowcase(CCObject*) { if (g_inputs.empty()) { showStatus("NO DATA"); return; } showMessage(createShowcase()); showStatus("SHOWCASE COMPLETE"); }
};

// ------------------------ Gameplay hooks ------------------------

class $modify(MyPlayLayer, PlayLayer) {
    void update(float dt) {
        if (g_recordRequested) {
            g_recordRequested = false;
            g_recording = true;
            g_frame = 0;
        }
        PlayLayer::update(dt);
        if (g_recording) ++g_frame;
    }
};

class $modify(MyBaseGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        if (g_recording && PlayLayer::get()) {
            g_inputs.push_back({g_frame, button, down, isPlayer1});
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

static void openFramePerfect() {
    auto popup = FramePerfectPopup::create();
    if (popup) popup->show();
}

class $modify(MyMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        auto menu = this->getChildByID("bottom-menu");
        if (menu && !menu->getChildByID("frameperfect-button")) {
            auto sprite = CCSprite::createWithSpriteFrameName("GJ_likeBtn_001.png");
            if (sprite) {
                auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(MyMenuLayer::openFrameWindow));
                button->setID("frameperfect-button");
                menu->addChild(button);
                menu->updateLayout();
            }
        }
        return true;
    }
    void openFrameWindow(CCObject*) { openFramePerfect(); }
};

class $modify(MyPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = this->getChildByID("right-button-menu");
        if (menu && menu->getChildByID("frameperfect-button")) return;
        auto sprite = CCSprite::createWithSpriteFrameName("GJ_likeBtn_001.png");
        if (!sprite) return;
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(MyPauseLayer::openFrameWindow));
        button->setID("frameperfect-button");
        if (menu) {
            menu->addChild(button);
            menu->updateLayout();
        } else {
            auto newMenu = CCMenu::create();
            newMenu->addChild(button);
            auto size = CCDirector::get()->getWinSize();
            newMenu->setPosition({size.width - 40.f, 40.f});
            this->addChild(newMenu);
        }
    }
    void openFrameWindow(CCObject*) { openFramePerfect(); }
};


