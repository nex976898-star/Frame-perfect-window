#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <gdr/gdr.hpp>
#include <asp/fs/std.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <functional>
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
static size_t g_next = 0, g_click = 0;
static bool g_injecting = false, g_cancel = false;
static int g_stall = 0;
static size_t g_shown = 0; // clicks ya mostrados en Ver
static std::chrono::steady_clock::time_point g_scanStart;
static int64_t g_lastFrame = -1;
static std::string g_name = "Sin macro";
static bool g_hud = true, g_sound = true, g_circles = true;
struct RowInfo { int min, max; ccColor3B color; char const* name; };
static const RowInfo ROWS[] = {
    {1,1,{255,70,70},"1"}, {2,2,{255,160,60},"2"}, {3,3,{255,240,90},"3"},
    {4,4,{255,255,255},"4"}, {5,6,{110,255,130},"5-6"},
    {7,8,{110,200,255},"7-8"}, {9,99,{150,130,255},"9+"}
};
static int countRow(RowInfo const& row, size_t limit = SIZE_MAX) {
    return std::count_if(g_windows.begin(), g_windows.begin() + std::min(limit, g_windows.size()),
        [&](int w) { return w >= row.min && w <= row.max; });
}
static bool g_fast = true, g_watch = false, g_scan = false;
static bool g_dead = false, g_done = false;
static int g_side = 0, g_offset = 0, g_window = 1; // side: 0 base, -1 antes, 1 después
static int64_t g_end = 0;
static int64_t g_target = 0; // frame (240 Hz) en que la macro completa el nivel
struct Snap { int64_t frame; Ref<CheckpointObject> cp; };
static std::vector<Snap> g_snaps;
static std::chrono::steady_clock::time_point g_lastUpdate = std::chrono::steady_clock::now();
static void* g_wdOwner = nullptr;

static int64_t frameNow(GJBaseGameLayer* l) {
    return std::llround(l->m_gameState.m_levelTime * 240.0);
}
static float percentNow(PlayLayer* pl) {
    if (g_macro.empty()) return 0.f;
    float total = g_target > 0 ? float(g_target) : float(g_macro.back().frame + 480);
    return std::clamp(100.f * frameNow(pl) / total, 0.f, 100.f);
}
static bool g_ours = false;        // true mientras el reinicio lo hace el mod
static std::string g_reason;       // como se detecto la muerte
static CCPoint g_lastPos = {0.f, 0.f};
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

static std::string fileName(std::filesystem::path const& path) {
    return std::string(asp::fs::Path::fromStdPath(path.filename()).string());
}

// cada macro tiene su archivo de resultados, segun su contenido
static std::filesystem::path resultsPath() {
    uint64_t hash = 1469598103934665603ull;
    for (auto const& e : g_macro)
        hash = (hash ^ uint64_t(e.frame * 8 + e.button * 2 + e.down + (e.p1 ? 0 : 1000000007))) * 1099511628211ull;
    auto dir = Mod::get()->getSaveDir().toStdPath();
    if (!dir.isOk()) return {};
    return dir.unwrap() / fmt::format("{:016x}.fpw", hash);
}
static void saveResults() {
    std::ofstream file(resultsPath(), std::ios::trunc);
    for (int w : g_windows) file << w << '\n';
}
static bool loadResults() {
    std::ifstream file(resultsPath());
    std::vector<int> loaded;
    for (int w; file >> w;) loaded.push_back(w);
    if (loaded.empty() || loaded.size() != g_presses.size()) return false;
    g_windows = std::move(loaded);
    return true;
}

static void clearMarks(PlayLayer* pl);
static void hideHUD(PlayLayer* pl);
static void updateHUD(PlayLayer* pl);

static std::string importFile(std::filesystem::path const& path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    auto res = FPReplay::importData(bytes);
    if (!res.isOk()) return "GDR2 invalido";
    auto replay = res.unwrap();
    if (replay.framerate <= 0) return "FPS invalidos";

    g_macro.clear(); g_presses.clear(); g_windows.clear();
    g_scan = g_watch = false;
    g_name = fileName(path);
    for (auto const& in : replay.inputs) {
        int64_t f = std::llround(in.frame * 240.0 / replay.framerate);
        g_macro.push_back({f, static_cast<int>(in.button), in.down, !in.player2});
    }
    std::stable_sort(g_macro.begin(), g_macro.end(),
        [](Ev const& a, Ev const& b) { return a.frame < b.frame; });
    for (size_t i = 0; i < g_macro.size(); ++i)
        if (g_macro[i].down) g_presses.push_back(i);
    {
        // la duracion puede venir en segundos o en frames: se elige la que cuadra con los clicks
        double lastRaw = 0;
        for (auto const& in : replay.inputs) lastRaw = std::max<double>(lastRaw, double(in.frame));
        double dur = replay.duration;
        double frames = dur >= lastRaw * 0.8 ? dur * 240.0 / replay.framerate : dur * 240.0;
        int64_t last = g_macro.empty() ? 0 : g_macro.back().frame;
        g_target = std::max<int64_t>(int64_t(frames), last + 120);
    }

    bool saved = loadResults();
    if (auto pl = PlayLayer::get()) {
        clearMarks(pl);
        hideHUD(pl);
        if (saved) updateHUD(pl);
    }
    return fmt::format("{}\nClicks: {}{}", fileName(path), g_presses.size(),
        saved ? "\nYa estaba analizada: resultados cargados." : "");
}

// ---------------- Visual ----------------

static void clearMarks(PlayLayer* pl) {
    while (auto n = pl->m_objectLayer->getChildByID("fp-mark"))
        n->removeFromParent();
}

static void updateHUD(PlayLayer* pl) {
    float top = CCDirector::get()->getWinSize().height - 80.f;
    for (int i = 0; i < 7; ++i) {
        auto id = fmt::format("fp-row-{}", i);
        auto label = static_cast<CCLabelBMFont*>(pl->getChildByID(id));
        if (!label) {
            label = CCLabelBMFont::create("", "bigFont.fnt");
            label->setID(id);
            label->setScale(0.3f);
            label->setAnchorPoint({0.f, 1.f});
            label->setPosition({5.f, top - i * 12.f});
            label->setColor(ROWS[i].color);
            pl->addChild(label, 1000);
        }
        label->setString(fmt::format("{}: {}", ROWS[i].name, countRow(ROWS[i], g_watch ? g_shown : SIZE_MAX)).c_str());
        label->setVisible(g_hud && (g_watch || g_scan));
    }
}

static void hideHUD(PlayLayer* pl) {
    for (int i = 0; i < 7; ++i)
        if (auto n = pl->getChildByID(fmt::format("fp-row-{}", i))) n->removeFromParent();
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
    mark->setVisible(g_circles);
    pl->m_objectLayer->addChild(mark, 1000);
    if (g_sound) FMODAudioEngine::sharedEngine()->playEffect(
        "playSound_01.ogg", 0.8f + std::min(window, 12) * 0.08f, 0.f, 0.7f);
}

static void hideProgress(PlayLayer* pl) {
    if (auto n = pl->getChildByID("fp-progress")) n->removeFromParent();
}

static void showProgress(PlayLayer* pl) {
    auto size = CCDirector::get()->getWinSize();
    hideProgress(pl);
    auto node = CCNode::create();
    node->setID("fp-progress");
    auto strip = CCLayerColor::create({0, 0, 0, 150}, size.width, 66.f);
    node->addChild(strip);
    auto add = [&](std::string const& text, float y, float scale, ccColor3B color = {255, 255, 255}) {
        auto label = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");
        label->setScale(scale);
        label->setColor(color);
        label->setPosition({size.width / 2, y});
        node->addChild(label);
    };
    float spent = std::chrono::duration<float>(std::chrono::steady_clock::now() - g_scanStart).count();
    auto eta = g_click == 0 ? std::string("?")
        : fmt::format("{}s", int(spent / g_click * (g_presses.size() - g_click)));
    if (g_side == 0) {
        add(fmt::format("Paso 1/2: revisando que el bot no muera  {}%", int(percentNow(pl))),
            50.f, 0.4f, {255, 220, 120});
        add(fmt::format("{} clicks en la macro  |  {} estados guardados", g_presses.size(), g_snaps.size()), 32.f, 0.4f);
    } else {
        add(fmt::format("Paso 2/2: contando ventanas  {}/{}", g_click, g_presses.size()),
            50.f, 0.4f, {120, 255, 190});
        add(fmt::format("click {} de {}  |  ETA ~{}", g_click + 1, g_presses.size(), eta), 32.f, 0.4f);
    }
    add(fmt::format("{}  |  prueba {}  |  toca la pantalla o pausa para cancelar", g_name,
        g_side == 0 ? 0 : g_offset), 12.f, 0.25f, {180, 180, 210});
    pl->addChild(node, 999);
}

static void openMenu();

// Termina: quita la pantalla, reinicia y pausa para que no se trabe
static void finishScan(PlayLayer* pl, char const* title, char const* text) {
    g_scan = false;
    g_snaps.clear();
    hideProgress(pl);
    if (pl->m_objectLayer) pl->m_objectLayer->removeChildByID("fp-trail");
    g_ours = true;
    pl->resetLevel();
    g_ours = false;
    updateHUD(pl);
    pl->pauseGame(false);
    openMenu();
    FLAlertLayer::create(title, text, "OK")->show();
}

// ---------------- Motor de analisis ----------------

// Prepara el siguiente intento: mueve el click actual (y su soltar)
static bool prepareRun() {
    g_run = g_macro;
    if (g_side == 0) {
        g_end = INT64_MAX / 2; // la revision termina al final del nivel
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
    if (g_target > 0) g_end = std::max<int64_t>(std::min<int64_t>(g_end, g_target - 60), moved + 10);
    return true;
}

static int g_ticks = 0;

// Estados guardados del juego durante la primera pasada, para no empezar
// cada prueba desde el principio del nivel

// hay algun boton mantenido justo antes de este cuadro?
static bool heldBefore(int64_t frame) {
    std::map<std::pair<int, bool>, bool> held;
    for (auto const& e : g_macro) {
        if (e.frame >= frame) break;
        held[{e.button, e.p1}] = e.down;
    }
    for (auto const& entry : held)
        if (entry.second) return true;
    return false;
}

static void maybeSnap(PlayLayer* pl) {
    auto frame = frameNow(pl);
    if (!g_snaps.empty() && frame - g_snaps.back().frame < 120) return;
    if (heldBefore(frame)) return;
    if (auto cp = pl->createCheckpoint())
        g_snaps.push_back({frame, Ref<CheckpointObject>(cp)});
}

static void startRun(PlayLayer* pl) {
    g_ticks = 0;
    g_dead = g_done = g_cancel = false;
    g_reason.clear();
    g_stall = 0;
    g_lastFrame = -1;
    g_ours = true;
    g_next = 0;
    if (g_side == 0) {
        g_snaps.clear();
        pl->resetLevel();
        g_ours = false;
        return;
    }
    // el estado guardado mas cercano antes de lo que se va a mover
    int64_t limit = g_macro[g_presses[g_click]].frame - maxSide() - 2;
    Snap const* use = nullptr;
    for (auto const& snap : g_snaps)
        if (snap.frame <= limit) use = &snap;
    if (!use) {
        pl->resetLevel(); // click muy cerca del inicio: desde cero
        g_ours = false;
        return;
    }
    pl->loadFromCheckpoint(use->cp.data());
    pl->m_gameState.m_levelTime = use->frame / 240.0;
    while (g_next < g_run.size() && g_run[g_next].frame < use->frame) ++g_next;
    g_injecting = true; // soltar botones por si quedo alguno apretado
    pl->handleButton(false, 1, true);
    pl->handleButton(false, 1, false);
    g_injecting = false;
    g_ours = false;
}

// Decide que probar despues de cada intento
static void nextRun(PlayLayer* pl, bool survived) {
    if (g_side == 0) {
        if (!survived) {
            finishScan(pl, "El bot murio", fmt::format("El bot murio en el segundo {:.1f} ({}). No se analizo; revisa la macro.",
                frameNow(pl) / 240.0, g_reason).c_str());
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
            showProgress(pl);
            if (++g_click >= g_presses.size()) {
                saveResults();
                finishScan(pl, "Listo", "Analisis terminado y guardado. Pulsa Ver.");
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
    void handleButton(bool down, int button, bool isPlayer1) {
        // durante el analisis, un toque tuyo cancela
        if (g_scan && !g_injecting) {
            if (down) g_cancel = true;
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
    void processCommands(float dt, bool halfTick, bool lastTick) {
        GJBaseGameLayer::processCommands(dt, halfTick, lastTick);
        if ((!g_scan && !g_watch) || !PlayLayer::get()) return;
        auto frame = frameNow(this);
        while (g_next < g_run.size() && g_run[g_next].frame <= frame) {
            auto const in = g_run[g_next++];
            g_injecting = true;
            this->handleButton(in.down, in.button, in.p1);
            g_injecting = false;
            if (!g_watch || !in.down) continue;
            // número de click = cuántos clicks hubo antes en la macro
            size_t n = std::count_if(g_run.begin(), g_run.begin() + g_next - 1,
                [](Ev const& e) { return e.down; });
            if (n < g_windows.size()) {
                g_shown = n + 1;
                updateHUD(PlayLayer::get());
                auto player = in.p1 ? m_player1 : m_player2;
                showWindow(PlayLayer::get(), player->getPosition(), g_windows[n]);
            }
        }
    }
};

// procesa el final de una prueba cuando el juego ya no actualiza solo
static void processEnd(PlayLayer* pl) {
    if (g_scan && (g_dead || g_done)) nextRun(pl, !g_dead);
}

class $modify(FPPlayLayer, PlayLayer) {
    // vigila que el analisis no se quede parado (por ejemplo al final del nivel)
    void watchdog(float) {
        if (!g_scan) return;
        if (g_cancel) {
            finishScan(this, "Cancelado", "Analisis detenido.");
            return;
        }
        if (std::chrono::steady_clock::now() - g_lastUpdate > std::chrono::milliseconds(1500)) {
            g_done = true; // el juego dejo de actualizar: el nivel termino
            g_lastUpdate = std::chrono::steady_clock::now();
            processEnd(this);
        }
    }
    void update(float dt) {
        g_lastUpdate = std::chrono::steady_clock::now();
        if (g_wdOwner != this) {
            g_wdOwner = this;
            this->schedule(schedule_selector(FPPlayLayer::watchdog), 0.25f);
        }
        if (!g_scan) { PlayLayer::update(dt); return; }
        // trabaja unos milisegundos y deja que la pantalla responda
        auto start = std::chrono::steady_clock::now();
        auto budget = std::chrono::milliseconds(g_fast ? 30 : 20);
        do {
            PlayLayer::update(1.f / 60.f);
            if (g_cancel) {
                finishScan(this, "Cancelado", "Analisis detenido.");
                return;
            }
            auto frame = frameNow(this);
            g_stall = frame > g_lastFrame ? 0 : g_stall + 1;
            g_lastFrame = frame;
            if ((m_player1 && m_player1->m_isDead) || (m_player2 && m_player2->m_isDead)) {
                g_dead = true;
                if (g_reason.empty()) g_reason = "estado del jugador";
            }
            if (g_side == 0) {
                if (!g_dead) maybeSnap(this);
                // el bot ya hizo todos sus clicks y sobrevivio 2 segundos mas
                int64_t stop = g_macro.back().frame + 480;
                if (g_target > 0) stop = std::min<int64_t>(stop, g_target - 60); // antes de la animacion final
                if (frame >= stop) g_done = true;
            }
            if (g_stall > 120 || ++g_ticks > (g_side == 0 ? g_macro.back().frame : g_end) / 4 + 2400)
                g_done = true;
            if (g_dead || g_done || (g_side != 0 && frame >= g_end))
                nextRun(this, !g_dead);
        } while (g_scan && std::chrono::steady_clock::now() - start < budget);
        if (g_scan) showProgress(this);
    }
    void resetLevel() {
        PlayLayer::resetLevel();
        // un reinicio que no hizo el mod durante el analisis es una muerte
        if (g_scan && !g_ours) {
            g_dead = true;
            g_reason = "reinicio del juego";
        }
        g_next = 0;
        g_shown = 0;
        if (m_objectLayer) clearMarks(this);
        if (g_watch) updateHUD(this);
    }
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (g_scan && object != m_anticheatSpike) {
            g_dead = true;
            g_reason = "choque";
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }
    void levelComplete() {
        if (g_scan) { g_done = true; return; }
        PlayLayer::levelComplete();
    }
    // pausar (boton o tecla atras) cancela el analisis
    void pauseGame(bool p0) {
        if (g_scan) { g_cancel = true; return; }
        PlayLayer::pauseGame(p0);
    }
    void onQuit() {
        g_scan = g_watch = false;
        g_snaps.clear();
        PlayLayer::onQuit();
    }
};

// ---------------- Menu ----------------

// Lista de macros guardadas, 4 por pagina
class FPListPopup : public Popup {
protected:
    std::vector<std::filesystem::path> m_files;
    CCNode* m_list = nullptr;
    size_t m_page = 0;
    std::function<void()> m_after;

    bool init() {
        if (!Popup::init(380.f, 260.f)) return false;
        this->setTitle("Macros guardadas");
        m_files = findMacros();
        m_list = CCNode::create();
        m_mainLayer->addChild(m_list);

        auto arrows = CCMenu::create();
        arrows->setPosition({0.f, 0.f});
        m_mainLayer->addChild(arrows);
        auto prev = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("<"), this, menu_selector(FPListPopup::onPrev));
        prev->setPosition({60.f, 25.f});
        arrows->addChild(prev);
        auto next = CCMenuItemSpriteExtra::create(
            ButtonSprite::create(">"), this, menu_selector(FPListPopup::onNext));
        next->setPosition({320.f, 25.f});
        arrows->addChild(next);
        rebuild();
        return true;
    }
    size_t pages() { return std::max<size_t>(1, (m_files.size() + 3) / 4); }

    void text(std::string const& value, CCPoint pos, float scale) {
        auto label = CCLabelBMFont::create(value.c_str(), "bigFont.fnt");
        label->setAnchorPoint({0.f, 0.5f});
        label->setPosition(pos);
        label->setScale(scale);
        label->limitLabelWidth(240.f, scale, 0.15f);
        m_list->addChild(label);
    }
    void rebuild() {
        m_list->removeAllChildren();
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_list->addChild(menu);
        if (m_files.empty()) text("No hay archivos .gdr2", {70.f, 130.f}, 0.45f);

        for (size_t i = m_page * 4; i < m_files.size() && i < m_page * 4 + 4; ++i) {
            float y = 200.f - (i - m_page * 4) * 42.f;
            std::error_code ec;
            auto bytes = std::filesystem::file_size(m_files[i], ec);
            text(fileName(m_files[i]), {20.f, y + 7.f}, 0.4f);
            text(ec ? "?" : fmt::format("{} B", bytes), {20.f, y - 10.f}, 0.25f);
            auto sprite = ButtonSprite::create("Importar");
            sprite->setScale(0.65f);
            auto item = CCMenuItemSpriteExtra::create(
                sprite, this, menu_selector(FPListPopup::onPick));
            item->setTag(static_cast<int>(i));
            item->setPosition({325.f, y});
            menu->addChild(item);
        }
        text(fmt::format("{} macros | {} de {}", m_files.size(), m_page + 1, pages()),
            {110.f, 25.f}, 0.3f);
    }
public:
    static FPListPopup* create(std::function<void()> after) {
        auto ret = new FPListPopup();
        ret->m_after = std::move(after);
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
    void onPrev(CCObject*) { m_page = (m_page + pages() - 1) % pages(); rebuild(); }
    void onNext(CCObject*) { m_page = (m_page + 1) % pages(); rebuild(); }
    void onPick(CCObject* sender) {
        size_t i = static_cast<CCNode*>(sender)->getTag();
        if (i >= m_files.size()) return;
        auto result = importFile(m_files[i]);
        if (m_after) m_after();
        FLAlertLayer::create("Macro", result, "OK")->show();
    }
};

class FPPopup : public Popup {
protected:
    CCNode* m_body = nullptr;
    CCMenu* m_menu = nullptr;
    int m_tab = 0;

    bool init() {
        if (!Popup::init(420.f, 280.f)) return false;
        this->setTitle("FramePerfect");
        auto back = CCLayerGradient::create({35, 20, 90, 255}, {10, 110, 140, 255});
        back->setContentSize({404.f, 264.f});
        back->setPosition({8.f, 8.f});
        m_mainLayer->addChild(back, -1);
        m_body = CCNode::create();
        m_mainLayer->addChild(m_body);
        rebuild();
        return true;
    }
    void panel(float x, float y, float w, float h, ccColor4B color = {5, 5, 30, 150}) {
        auto box = CCLayerColor::create(color, w, h);
        box->setPosition({x, y});
        m_body->addChild(box);
    }
    void text(std::string const& value, float x, float y, float scale,
              ccColor3B color = {255, 255, 255}, float width = 200.f) {
        auto label = CCLabelBMFont::create(value.c_str(), "bigFont.fnt");
        label->setPosition({x, y});
        label->setColor(color);
        label->limitLabelWidth(width, scale, 0.1f);
        m_body->addChild(label);
    }
    CCMenuItemSpriteExtra* button(std::string const& value, float x, float y,
                                  SEL_MenuHandler callback, float scale = 0.7f,
                                  char const* texture = "GJ_button_02.png") {
        auto sprite = ButtonSprite::create(value.c_str(), "bigFont.fnt", texture, 1.f);
        sprite->setScale(scale);
        auto item = CCMenuItemSpriteExtra::create(sprite, this, callback);
        item->setPosition({x, y});
        m_menu->addChild(item);
        return item;
    }
    // se redibuja en el siguiente cuadro para no borrar el boton que se esta tocando
    void refresh() {
        queueInMainThread([self = Ref<FPPopup>(this)] { self->rebuild(); });
    }
    void rebuild() {
        m_body->removeAllChildren();
        m_menu = CCMenu::create();
        m_menu->setPosition({0.f, 0.f});
        m_body->addChild(m_menu, 1);

        char const* tabs[] = {"Contador", "Macro", "HUD", "Ajustes"};
        for (int i = 0; i < 4; ++i) {
            auto item = button(tabs[i], 60.f + i * 100.f, 230.f,
                menu_selector(FPPopup::onTab), 0.55f,
                i == m_tab ? "GJ_button_03.png" : "GJ_button_04.png");
            item->setTag(i);
            if (i == m_tab) panel(25.f + i * 100.f, 213.f, 70.f, 3.f, {255, 90, 200, 255});
        }

        bool done = !g_presses.empty() && g_windows.size() == g_presses.size();
        panel(15.f, 182.f, 390.f, 26.f);
        text(g_name, 100.f, 195.f, 0.4f, {255, 255, 255}, 160.f);
        text(fmt::format("{} clicks | 240 TPS", g_presses.size()), 250.f, 195.f, 0.3f);
        text(done ? "Analizado" : "Sin analizar", 355.f, 195.f, 0.3f, {180, 180, 200}, 90.f);

        if (m_tab == 0) {
            panel(15.f, 15.f, 145.f, 160.f);
            for (int i = 0; i < 7; ++i) {
                float y = 163.f - i * 22.f;
                auto c = ROWS[i].color;
                panel(20.f, y - 10.f, 135.f, 20.f, {c.r, c.g, c.b, 55});
                panel(20.f, y - 10.f, 5.f, 20.f, {c.r, c.g, c.b, 255});
                text(ROWS[i].name, 55.f, y, 0.4f, c);
                text(done ? std::to_string(countRow(ROWS[i])) : "-", 135.f, y, 0.4f);
            }
            button(g_scan ? "DETENER" : "ANALIZAR", 287.f, 150.f,
                menu_selector(FPPopup::onAnalyze), 1.f,
                g_scan ? "GJ_button_06.png" : "GJ_button_01.png");
            button(g_watch ? "Salir de Ver" : "Ver", 287.f, 100.f, menu_selector(FPPopup::onWatch),
                0.8f, "GJ_button_03.png");
            text("Modo", 215.f, 45.f, 0.4f);
            button(g_fast ? "Fast" : "Normal", 330.f, 45.f, menu_selector(FPPopup::onMode));
        } else if (m_tab == 1) {
            button("Importar", 210.f, 120.f, menu_selector(FPPopup::onImport), 1.f);
            text("Graba con Eclipse y luego importa el .gdr2", 210.f, 60.f, 0.35f,
                {200, 200, 220}, 360.f);
        } else if (m_tab == 2) {
            toggle("Filas del contador", g_hud, 0, 145.f);
            toggle("Circulos", g_circles, 1, 100.f);
            toggle("Sonidos", g_sound, 2, 55.f);
        } else {
            text("Modo de analisis", 140.f, 130.f, 0.45f);
            button(g_fast ? "Fast" : "Normal", 330.f, 130.f, menu_selector(FPPopup::onMode));
            text("Borrar resultados", 140.f, 75.f, 0.45f);
            button("Reset", 330.f, 75.f, menu_selector(FPPopup::onReset));
        }
    }
    void toggle(char const* name, bool on, int tag, float y) {
        panel(40.f, y - 18.f, 340.f, 36.f);
        text(name, 150.f, y, 0.45f);
        button(on ? "SI" : "NO", 330.f, y, menu_selector(FPPopup::onToggle), 0.7f,
            on ? "GJ_button_01.png" : "GJ_button_06.png")->setTag(tag);
    }
    bool ready() {
        char const* why = !PlayLayer::get() ? "Entra a un nivel primero"
            : g_presses.empty() ? "Importa una macro primero" : nullptr;
        if (why) FLAlertLayer::create("FramePerfect", why, "OK")->show();
        return !why;
    }
public:
    static FPPopup* create() {
        auto ret = new FPPopup();
        if (ret->init()) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
    void onTab(CCObject* sender) {
        m_tab = static_cast<CCNode*>(sender)->getTag();
        refresh();
    }
    void onToggle(CCObject* sender) {
        int tag = static_cast<CCNode*>(sender)->getTag();
        bool& value = tag == 0 ? g_hud : tag == 1 ? g_circles : g_sound;
        value = !value;
        if (auto pl = PlayLayer::get()) updateHUD(pl);
        refresh();
    }
    void onImport(CCObject*) {
        auto list = FPListPopup::create([self = Ref<FPPopup>(this)] { self->refresh(); });
        if (list) list->show();
    }
    void onMode(CCObject*) { g_fast = !g_fast; refresh(); }
    void onReset(CCObject*) {
        if (g_scan) return;
        g_windows.clear();
        if (auto pl = PlayLayer::get()) updateHUD(pl);
        refresh();
    }
    void onAnalyze(CCObject*) {
        if (!ready()) return;
        auto pl = PlayLayer::get();
        if (g_scan) {
            g_scan = false;
            hideProgress(pl);
            pl->resetLevel();
            refresh();
            return;
        }
        g_windows.clear(); g_click = 0; g_side = 0;
        g_scanStart = std::chrono::steady_clock::now();
        clearMarks(pl);
        g_watch = false; g_scan = true;
        prepareRun();
        startRun(pl);
        showProgress(pl);
        FLAlertLayer::create("FramePerfect", "Cierra, reanuda y no toques la pantalla.", "OK")->show();
        refresh();
    }
    void onWatch(CCObject*) {
        if (!ready()) return;
        auto pl = PlayLayer::get();
        if (g_watch) {
            g_watch = false;
            clearMarks(pl);
            hideHUD(pl);
            pl->resetLevel();
            refresh();
            return;
        }
        if (g_windows.size() != g_presses.size()) {
            FLAlertLayer::create("FramePerfect", "Primero termina de analizar esta macro.", "OK")->show();
            return;
        }
        g_scan = false; g_watch = true; g_run = g_macro;
        hideProgress(pl);
        pl->resetLevel();
        FLAlertLayer::create("FramePerfect", "Cierra y reanuda.", "OK")->show();
        refresh();
    }
};

static void openMenu() {
    if (auto popup = FPPopup::create()) popup->show();
}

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
