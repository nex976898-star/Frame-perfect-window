
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>

#include <fstream>
#include <vector>
#include <cstdint>

using namespace geode::prelude;

// =====================================
// FRAMEPERFECT ALPHA - RECORD ENGINE
// =====================================

struct RecordedInput {
    uint64_t frame;
    int button;
    bool down;
    bool player1;
};

static std::vector<RecordedInput> g_inputs;

static bool g_recordRequested = false;
static bool g_recording = false;
static uint64_t g_frame = 0;

// =====================================
// SAVE RECORDING
// =====================================

bool saveRecording() {
    auto path = (
        Mod::get()->getSaveDir() / "recording.csv"
    ).string();

    std::ofstream file(path);

    if (!file.is_open())
        return false;

    file << "frame,button,action,player\n";

    for (auto const& input : g_inputs) {
        file
            << input.frame << ","
            << input.button << ","
            << (input.down ? "DOWN" : "UP") << ","
            << (input.player1 ? "1" : "2")
            << "\n";
    }

    file.close();
    return true;
}

// =====================================
// FRAMEPERFECT POPUP
// =====================================

class FramePerfectPopup : public Popup {
protected:
    CCLabelBMFont* m_modeLabel = nullptr;
    CCLabelBMFont* m_statusLabel = nullptr;

    bool init() {
        if (!Popup::init(340.f, 270.f))
            return false;

        this->setTitle("FramePerfect Alpha");

        auto title = CCLabelBMFont::create(
            "FRAME PERFECT ANALYZER",
            "bigFont.fnt"
        );

        title->setScale(0.45f);
        title->setPosition({170.f, 220.f});
        m_mainLayer->addChild(title);

        m_modeLabel = CCLabelBMFont::create(
            "MODE: NORMAL",
            "bigFont.fnt"
        );

        m_modeLabel->setScale(0.45f);
        m_modeLabel->setPosition({170.f, 165.f});
        m_mainLayer->addChild(m_modeLabel);

        m_statusLabel = CCLabelBMFont::create(
            "READY",
            "goldFont.fnt"
        );

        m_statusLabel->setScale(0.38f);
        m_statusLabel->setPosition({170.f, 48.f});
        m_mainLayer->addChild(m_statusLabel);

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_mainLayer->addChild(menu);

        addButton(menu, "RECORD", 90.f, 135.f,
            menu_selector(FramePerfectPopup::onRecord),
            {181, 47, 56, 255});

        addButton(menu, "SAVE", 250.f, 135.f,
            menu_selector(FramePerfectPopup::onSave),
            {38, 138, 84, 255});

        addButton(menu, "RECORDINGS", 170.f, 108.f,
            menu_selector(FramePerfectPopup::onRecordings),
            {39, 119, 199, 255});

        addButton(menu, "FAST", 75.f, 75.f,
            menu_selector(FramePerfectPopup::onFast),
            {209, 138, 32, 255});

        addButton(menu, "NORMAL", 170.f, 75.f,
            menu_selector(FramePerfectPopup::onNormal),
            {40, 122, 192, 255});

        addButton(menu, "PERFECT", 265.f, 75.f,
            menu_selector(FramePerfectPopup::onPerfect),
            {120, 60, 181, 255});

        addButton(menu, "ANALYZE", 95.f, 22.f,
            menu_selector(FramePerfectPopup::onAnalyze),
            {192, 91, 36, 255});

        addButton(menu, "START", 245.f, 22.f,
            menu_selector(FramePerfectPopup::onStart),
            {22, 141, 145, 255});

        return true;
    }

    // =================================
    // COLORED BUTTON CREATOR
    // =================================

    void addButton(
        CCMenu* menu,
        const char* text,
        float x,
        float y,
        SEL_MenuHandler callback,
        ccColor4B color
    ) {
        auto background = CCLayerColor::create(
            color,
            110.f,
            28.f
        );

        auto label = CCLabelBMFont::create(
            text,
            "bigFont.fnt"
        );

        label->setScale(0.42f);
        label->setPosition({55.f, 14.f});
        label->setColor({255, 255, 255});

        background->addChild(label);

        auto button = CCMenuItemSpriteExtra::create(
            background,
            this,
            callback
        );

        button->setPosition({x, y});
        menu->addChild(button);
    }

    void showStatus(const char* message) {
        if (m_statusLabel)
            m_statusLabel->setString(message);
    }

    void showPending(const char* message) {
        FLAlertLayer::create(
            "FramePerfect Alpha",
            message,
            "OK"
        )->show();
    }

public:
    static FramePerfectPopup* create() {
        auto ret = new FramePerfectPopup();

        if (ret->init()) {
            ret->autorelease();
            return ret;
        }

        delete ret;
        return nullptr;
    }

    // =================================
    // RECORD
    // =================================

    void onRecord(CCObject*) {
        if (g_recording || g_recordRequested) {
            showStatus("ALREADY RECORDING");
            return;
        }

        g_inputs.clear();
        g_frame = 0;
        g_recordRequested = true;

        showStatus("RECORD ARMED");
    }

    // =================================
    // SAVE
    // =================================

    void onSave(CCObject*) {
        g_recordRequested = false;
        g_recording = false;

        if (saveRecording()) {
            showStatus("RECORDING SAVED");

            showPending(
                "Recording saved as recording.csv in the mod save folder."
            );
        }
        else {
            showStatus("SAVE FAILED");

            showPending(
                "Could not save the recording."
            );
        }
    }

    // =================================
    // RECORDINGS
    // =================================

    void onRecordings(CCObject*) {
        showPending(
            "Saved recordings will appear here in a future update."
        );
    }

    // =================================
    // ANALYSIS MODES
    // =================================

    void onFast(CCObject*) {
        m_modeLabel->setString("MODE: FAST");
        showStatus("FAST SELECTED");
    }

    void onNormal(CCObject*) {
        m_modeLabel->setString("MODE: NORMAL");
        showStatus("NORMAL SELECTED");
    }

    void onPerfect(CCObject*) {
        m_modeLabel->setString("MODE: PERFECT");
        showStatus("PERFECT SELECTED");
    }

    // =================================
    // ANALYZE
    // =================================

    void onAnalyze(CCObject*) {
        showPending(
            "The real Frame Window analyzer is still being developed."
        );
    }

    // =================================
    // START
    // =================================

    void onStart(CCObject*) {
        showPending(
            "The Frame Window showcase is still being developed."
        );
    }
};

// =====================================
// PLAYLAYER - FRAME COUNTER
// =====================================

class $modify(MyPlayLayer, PlayLayer) {
    void update(float dt) {
        PlayLayer::update(dt);

        if (g_recordRequested) {
            g_recordRequested = false;
            g_recording = true;
            g_frame = 0;
        }

        if (g_recording) {
            ++g_frame;
        }
    }
};

// =====================================
// INPUT CAPTURE
// =====================================

class $modify(MyBaseGameLayer, GJBaseGameLayer) {
    void handleButton(
        bool down,
        int button,
        bool isPlayer1
    ) {
        if (
            g_recording &&
            PlayLayer::get() == this
        ) {
            g_inputs.push_back({
                g_frame,
                button,
                down,
                isPlayer1
            });
        }

        GJBaseGameLayer::handleButton(
            down,
            button,
            isPlayer1
        );
    }
};

// =====================================
// OPEN WINDOW
// =====================================

void openFramePerfect() {
    auto popup = FramePerfectPopup::create();

    if (popup)
        popup->show();
}

// =====================================
// MAIN MENU BUTTON
// =====================================

class $modify(MyMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init())
            return false;

        auto menu = this->getChildByID("bottom-menu");

        if (menu) {
            auto sprite = CCSprite::createWithSpriteFrameName(
                "GJ_likeBtn_001.png"
            );

            if (sprite) {
                auto button = CCMenuItemSpriteExtra::create(
                    sprite,
                    this,
                    menu_selector(MyMenuLayer::openFrameWindow)
                );

                menu->addChild(button);
                menu->updateLayout();
            }
        }

        return true;
    }

    void openFrameWindow(CCObject*) {
        openFramePerfect();
    }
};

// =====================================
// PAUSE MENU BUTTON
// =====================================

class $modify(MyPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto sprite = CCSprite::createWithSpriteFrameName(
            "GJ_likeBtn_001.png"
        );

        if (!sprite)
            return;

        auto button = CCMenuItemSpriteExtra::create(
            sprite,
            this,
            menu_selector(MyPauseLayer::openFrameWindow)
        );

        auto menu = this->getChildByID("right-button-menu");

        if (menu) {
            menu->addChild(button);
            menu->updateLayout();
        }
        else {
            auto newMenu = CCMenu::create();
            newMenu->addChild(button);

            auto winSize = CCDirector::get()->getWinSize();

            newMenu->setPosition({
                winSize.width - 40.f,
                40.f
            });

            this->addChild(newMenu);
        }
    }

    void openFrameWindow(CCObject*) {
        openFramePerfect();
    }
};


