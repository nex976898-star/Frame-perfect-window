
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>

using namespace geode::prelude;

// =====================================
// FRAMEPERFECT ALPHA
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

        auto subtitle = CCLabelBMFont::create(
            "RECORD - ANALYZE - SHOWCASE",
            "goldFont.fnt"
        );

        subtitle->setScale(0.35f);
        subtitle->setPosition({170.f, 198.f});
        m_mainLayer->addChild(subtitle);

        m_modeLabel = CCLabelBMFont::create(
            "MODE: NORMAL",
            "bigFont.fnt"
        );

        m_modeLabel->setScale(0.45f);
        m_modeLabel->setPosition({170.f, 165.f});
        m_mainLayer->addChild(m_modeLabel);

        m_statusLabel = CCLabelBMFont::create(
            "WAITING FOR RECORDING",
            "goldFont.fnt"
        );

        m_statusLabel->setScale(0.38f);
        m_statusLabel->setPosition({170.f, 48.f});
        m_mainLayer->addChild(m_statusLabel);

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_mainLayer->addChild(menu);

        addButton(menu, "RECORD", 90.f, 135.f,
            menu_selector(FramePerfectPopup::onRecord));

        addButton(menu, "SAVE", 250.f, 135.f,
            menu_selector(FramePerfectPopup::onSave));

        addButton(menu, "RECORDINGS", 170.f, 108.f,
            menu_selector(FramePerfectPopup::onRecordings));

        addButton(menu, "FAST", 75.f, 75.f,
            menu_selector(FramePerfectPopup::onFast));

        addButton(menu, "NORMAL", 170.f, 75.f,
            menu_selector(FramePerfectPopup::onNormal));

        addButton(menu, "PERFECT", 265.f, 75.f,
            menu_selector(FramePerfectPopup::onPerfect));

        addButton(menu, "ANALYZE", 95.f, 22.f,
            menu_selector(FramePerfectPopup::onAnalyze));

        addButton(menu, "START", 245.f, 22.f,
            menu_selector(FramePerfectPopup::onStart));

        return true;
    }

    void addButton(
        CCMenu* menu,
        const char* text,
        float x,
        float y,
        SEL_MenuHandler callback
    ) {
        auto label = CCLabelBMFont::create(
            text,
            "bigFont.fnt"
        );

        label->setScale(0.42f);

        auto button = CCMenuItemLabel::create(
            label,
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

    void showPending(const char* feature) {
        FLAlertLayer::create(
            "FramePerfect Alpha",
            feature,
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

    void onRecord(CCObject*) {
        showStatus("RECORD ENGINE NOT CONNECTED");
        showPending(
            "RECORD: Practice recording is not implemented yet."
        );
    }

    void onSave(CCObject*) {
        showStatus("SAVE ENGINE NOT CONNECTED");
        showPending(
            "SAVE: Recording storage is not implemented yet."
        );
    }

    void onRecordings(CCObject*) {
        showPending(
            "RECORDINGS: Saved recordings will appear here."
        );
    }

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

    void onAnalyze(CCObject*) {
        showStatus("ANALYZER NOT CONNECTED");
        showPending(
            "ANALYZE: The real Frame Window analyzer is still being developed."
        );
    }

    void onStart(CCObject*) {
        showStatus("SHOWCASE NOT CONNECTED");
        showPending(
            "START: The Frame Window showcase is still being developed."
        );
    }
};

// =====================================
// OPEN FRAMEPERFECT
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

