
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>

using namespace geode::prelude;

// =================================
// FRAME PERFECT ALPHA - VENTANA
// =================================

class FramePerfectPopup : public Popup {
protected:
    bool init() {
        if (!Popup::init(300.f, 180.f))
            return false;

        this->setTitle("FramePerfect Alpha");

        auto title = CCLabelBMFont::create(
            "FRAME PERFECT",
            "bigFont.fnt"
        );

        title->setScale(0.65f);
        title->setPosition({150.f, 115.f});
        m_mainLayer->addChild(title);

        auto info = CCLabelBMFont::create(
            "Analyzer coming soon!",
            "goldFont.fnt"
        );

        info->setScale(0.5f);
        info->setPosition({150.f, 75.f});
        m_mainLayer->addChild(info);

        return true;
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
};

// =================================
// ABRIR VENTANA
// =================================

void openFramePerfect() {
    FramePerfectPopup::create()->show();
}

// =================================
// BOTON MENU PRINCIPAL
// =================================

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

// =================================
// BOTON MENU DE PAUSA
// =================================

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
