#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <gdr/gdr.hpp>
#include <asp/fs/std.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace geode::prelude;

struct FPReplay : gdr::Replay<FPReplay, gdr::Input<>> {
    FPReplay() : Replay("FramePerfect", 1) {}
};

struct Ev { int64_t frame; int button; bool down; bool p1; };

static std::vector<Ev> g_macro;       // macro original
static std::vector<Ev> g_run;         // macro que se está reproduciendo
static std::vector<size_t> g_presses; // índices de los clicks en g_macro
static std::vector<int> g_windows;    // ventana de cada click
static size_t g_next = 0, g_file = 0, g_click = 0;
static bool g_fast = true, g_watch = false, g_scan = false;
static bool g_dead = false, g_done = false;
static int g_side = 0, g_offset = 0, g_window = 1; // side: 0 base, -1 antes, 1 después
static int64_t g_end = 0;

static int64_t frameNow(GJBaseGameLayer* l) {
    return std::llround(l->m_gameState.m_levelTime * 240.0);
}
static int maxSide() { return g_fast ? 6 : 16; }

// ---------------- Importar ----------------

static std::vector<std::filesystem::path> findMacros() {
    std::vector<std::filesystem::path> out;
    for (auto const& dir : {
        Mod::get()->getSaveDir(),
        dirs::getModsSaveDir() / "eclipse.eclipse-menu" / "replays"
    }) {
        auto converted = dir.toStdPath();
        if (!converted.isOk()) continue;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(converted.unwrap(), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".gdr2") out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

static std::string importNext() {
    auto files = findMacros();
    if (files.empty()) return "No encontre archivos .gdr2.\nCopialos en:\n" +
        std::string(Mod::get()->getSaveDir().string());

    auto path = files[g_file++ % files.size()];
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    auto res = FPReplay::importData(bytes);
    if (!res.isOk()) return "GDR2 invalido";
    auto replay = res.unwrap();
    if (replay.framerate <= 0) return "FPS invalidos";

    g_macro.clear(); g_presses.clear(); g_windows.clear();
    g_scan = g_watch = false;
    for (auto const& in : replay.inputs) {
        int64_t f = std::llround(in.frame * 240.0 / replay.framerate);
        g_macro.push_back({f, static_cast<int>(in.button), in.down, !in.player2});
    }
    std::stable_sort(g_macro.begin(), g_macro.end(),
        [](Ev const& a, Ev const& b) { return a.frame < b.frame; });
    for (size_t i = 0; i < g_macro.size(); ++i)
        if (g_macro[i].down) g_presses.push_back(i);

    return fmt::format("{}\nClicks: {}",
        std::string(asp::fs::Path::fromStdPath(path.filename()).string()),
        g_presses.size());
}

// ---------------- Visual ----------------

static void clearMarks(PlayLayer* pl) {
    while (auto n = pl->m_objectLayer->getChildByID("fp-mark"))
        n->removeFromParent();
}

static void updateHUD(PlayLayer* pl) {
    struct Row { int min, max; ccColor3B color; };
    static const Row rows[] = {
        {1,1,{255,70,70}}, {2,2,{255,160,60}}, {3,3,{255,240,90}},
        {4,4,{255,255,255}}, {5,6,{110,255,130}},
        {7,8,{110,200,255}}, {9,99,{150,130,255}}
    };
    float top = CCDirector::get()->getWinSize().height - 10.f;
    for (int i = 0; i < 7; ++i) {
        auto const& r = rows[i];
        int count = std::count_if(g_windows.begin(), g_windows.end(),
            [&](int w) { return w >= r.min && w <= r.max; });
        auto text = r.max == 99 ? fmt::format("{}+: {}", r.min, count)
            : r.min == r.max ? fmt::format("{}: {}", r.min, count)
            : fmt::format("{}-{}: {}", r.min, r.max, count);
        auto id = fmt::format("fp-row-{}", i);
        auto label = static_cast<CCLabelBMFont*>(pl->getChildByID(id));
        if (!label) {
            label = CCLabelBMFont::create("", "bigFont.fnt");
            label->setID(id);
            label->setScale(0.3f);
            label->setAnchorPoint({0.f, 1.f});
            label->setPosition({5.f, top - i * 12.f});
            label->setColor(r.color);
            pl->addChild(label, 1000);
        }
        label->setString(text.c_str());
    }
}

static void showWindow(PlayLayer* pl, CCPoint pos, int window) {
    auto color = window == 1 ? ccc4f(1, 0, 0, 1)
        : window <= 3 ? ccc4f(1, 1, 0, 1) : ccc4f(0, 1, 0, 1);
    auto mark = CCNode::create();
    mark->setID("fp-mark");
    mark->setPosition(pos);
    auto circle = CCDrawNode::create();
    circle->drawCircle({0.f, 0.f}, 18.f, {0, 0, 0, 0}, 1.5f, color, 32);
    mark->addChild(circle);
    auto label = CCLabelBMFont::create(std::to_string(window).c_str(), "bigFont.fnt");
    label->setScale(0.4f);
    mark->addChild(label);
    pl->m_objectLayer->addChild(mark, 1000);
    FMODAudioEngine::sharedEngine()->playEffect(
        "playSound_01.ogg", 0.8f + std::min(window, 12) * 0.08f, 0.f, 0.7f);
}

// ---------------- Motor de analisis ----------------

// Prepara el siguiente intento: mueve el click actual (y su soltar)
static bool prepareRun() {
    g_run = g_macro;
    if (g_side == 0) {
        g_end = g_macro.back().frame + 240;
        return true;
    }
    size_t i = g_presses[g_click];
    auto const press = g_macro[i];
    size_t release = i;
    for (size_t j = i + 1; j < g_macro.size(); ++j)
        if (!g_macro[j].down && g_macro[j].button == press.button && g_macro[j].p1 == press.p1) {
            release = j; break;
        }
    int64_t moved = press.frame + g_offset;
    if (moved < 0) return false;
    for (size_t j = 0; j < i; ++j) // no cruzar el evento anterior
        if (g_macro[j].button == press.button && g_macro[j].p1 == press.p1 && g_macro[j].frame >= moved)
            return false;
    g_run[i].frame = moved;
    if (release != i) {
        g_run[release].frame += g_offset;
        for (size_t j = release + 1; j < g_macro.size(); ++j)
            if (g_macro[j].button == press.button && g_macro[j].p1 == press.p1 &&
                g_macro[j].frame <= g_run[release].frame)
                return false;
    }
    std::stable_sort(g_run.begin(), g_run.end(),
        [](Ev const& a, Ev const& b) { return a.frame < b.frame; });
    g_end = g_click + 1 < g_presses.size()
        ? g_macro[g_presses[g_click + 1]].frame + 30
        : press.frame + 240;
    return true;
}

static void startRun(PlayLayer* pl) {
    g_dead = g_done = false;
    pl->resetLevel();
}

// Decide que probar despues de cada intento
static void nextRun(PlayLayer* pl, bool survived) {
    if (g_side == 0) {
        if (!survived) {
            g_scan = false;
            FLAlertLayer::create("Error", "La macro original muere. No se puede analizar.", "OK")->show();
            return;
        }
        g_side = -1; g_offset = -1; g_window = 1;
    } else if (survived) {
        ++g_window;
        if (std::abs(g_offset) < maxSide()) g_offset += g_side;
        else if (g_side == -1) { g_side = 1; g_offset = 1; }
        else g_side = 2; // click terminado
    } else if (g_side == -1) {
        g_side = 1; g_offset = 1;
    } else g_side = 2;

    while (true) {
        if (g_side == 2) {
            g_windows.push_back(g_window);
            updateHUD(pl);
            if (++g_click >= g_presses.size()) {
                g_scan = false;
                FLAlertLayer::create("Listo", "Analisis terminado. Pulsa VER.", "OK")->show();
                return;
            }
            g_side = -1; g_offset = -1; g_window = 1;
        }
        if (prepareRun()) break;
        if (g_side == -1) { g_side = 1; g_offset = 1; }
        else g_side = 2;
    }
    startRun(pl);
}

// ---------------- Hooks ----------------

class $modify(FPGameLayer, GJBaseGameLayer) {
    void processCommands(float dt, bool halfTick, bool lastTick) {
        GJBaseGameLayer::processCommands(dt, halfTick, lastTick);
        if ((!g_scan && !g_watch) || !PlayLayer::get()) return;
        auto frame = frameNow(this);
        while (g_next < g_run.size() && g_run[g_next].frame <= frame) {
            auto const in = g_run[g_next++];
            this->handleButton(in.down, in.button, in.p1);
            if (!g_watch || !in.down) continue;
            // número de click = cuántos clicks hubo antes en la macro
            size_t n = std::count_if(g_run.begin(), g_run.begin() + g_next - 1,
                [](Ev const& e) { return e.down; });
            if (n < g_windows.size()) {
                auto player = in.p1 ? m_player1 : m_player2;
                showWindow(PlayLayer::get(), player->getPosition(), g_windows[n]);
            }
        }
    }
};

class $modify(FPPlayLayer, PlayLayer) {
    void update(float dt) {
        if (!g_scan) { PlayLayer::update(dt); return; }
        int steps = g_fast ? 40 : 20; // acelera el análisis
        for (int i = 0; i < steps && g_scan; ++i) {
            PlayLayer::update(1.f / 60.f);
            if (g_dead || g_done || frameNow(this) >= g_end)
                nextRun(this, !g_dead);
        }
    }
    void resetLevel() {
        PlayLayer::resetLevel();
        g_next = 0;
        if (m_objectLayer) clearMarks(this);
    }
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (g_scan && object != m_anticheatSpike) { g_dead = true; return; }
        PlayLayer::destroyPlayer(player, object);
    }
    void levelComplete() {
        if (g_scan) { g_done = true; return; }
        PlayLayer::levelComplete();
    }
    void onQuit() {
        g_scan = g_watch = false;
        PlayLayer::onQuit();
    }
};

// ---------------- Menu ----------------

class FPPopup : public Popup {
protected:
    CCLabelBMFont* m_info = nullptr;
    CCMenu* m_menu = nullptr;

    bool init() {
        if (!Popup::init(320.f, 240.f)) return false;
        this->setTitle("FramePerfect");
        m_info = CCLabelBMFont::create("Importa una macro", "goldFont.fnt");
        m_info->setPosition({160.f, 185.f});
        m_info->setScale(0.45f);
        m_mainLayer->addChild(m_info);
        m_menu = CCMenu::create();
        m_menu->setPosition({0.f, 0.f});
        m_mainLayer->addChild(m_menu);
        add("IMPORTAR", 150.f, menu_selector(FPPopup::onImport));
        add("ANALIZAR", 115.f, menu_selector(FPPopup::onAnalyze));
        add("VER", 80.f, menu_selector(FPPopup::onWatch));
        add(g_fast ? "FAST" : "NORMAL", 45.f, menu_selector(FPPopup::onMode));
        return true;
    }
    void add(char const* text, float y, SEL_MenuHandler callback) {
        auto item = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, callback);
        item->setPosition({160.f, y});
        m_menu->addChild(item);
    }
    void say(std::string const& text) { m_info->setString(text.c_str()); }
    bool ready() {
        if (!PlayLayer::get()) say("Entra a un nivel primero");
        else if (g_presses.empty()) say("Importa una macro");
        else return true;
        return false;
    }
public:
    static FPPopup* create() {
        auto ret = new FPPopup();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
    void onImport(CCObject*) { say(importNext()); }
    void onMode(CCObject* sender) {
        g_fast = !g_fast;
        auto item = static_cast<CCMenuItemSpriteExtra*>(sender);
        static_cast<ButtonSprite*>(item->getNormalImage())->setString(g_fast ? "FAST" : "NORMAL");
    }
    void onAnalyze(CCObject*) {
        if (!ready()) return;
        g_windows.clear(); g_click = 0; g_side = 0;
        g_watch = false; g_scan = true;
        prepareRun();
        startRun(PlayLayer::get());
        say("Cierra, reanuda y no toques");
    }
    void onWatch(CCObject*) {
        if (!ready()) return;
        g_scan = false; g_watch = true; g_run = g_macro;
        PlayLayer::get()->resetLevel();
        updateHUD(PlayLayer::get());
        say("Cierra y reanuda");
    }
};

// Cambia estos 3 valores por los del cubo que quieras
static constexpr int ICON_ID = 1;
static const ccColor3B ICON_COLOR1 = {255, 255, 255};
static const ccColor3B ICON_COLOR2 = {0, 0, 0};

static CCMenuItemSpriteExtra* makeButton(CCObject* target, SEL_MenuHandler callback) {
    auto box = CCNode::create();
    box->setContentSize({40.f, 40.f});
    auto cube = SimplePlayer::create(ICON_ID);
    cube->setColors(ICON_COLOR1, ICON_COLOR2);
    cube->setPosition({20.f, 20.f});
    box->addChild(cube);
    auto button = CCMenuItemSpriteExtra::create(box, target, callback);
    button->setID("fp-button"_spr);
    return button;
}

class $modify(FPMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        if (auto menu = this->getChildByID("bottom-menu")) {
            menu->addChild(makeButton(this, menu_selector(FPMenuLayer::onFP)));
            menu->updateLayout();
        }
        return true;
    }
    void onFP(CCObject*) { if (auto p = FPPopup::create()) p->show(); }
};

class $modify(FPPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        // menu propio, no depende del diseño de otros mods
        auto button = makeButton(this, menu_selector(FPPauseLayer::onFP));
        auto menu = CCMenu::create();
        menu->setID("fp-menu"_spr);
        menu->setPosition({45.f, 30.f});
        menu->addChild(button);
        this->addChild(menu, 100);
    }
    void onFP(CCObject*) { if (auto p = FPPopup::create()) p->show(); }
};



