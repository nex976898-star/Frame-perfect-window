
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>

using namespace geode::prelude;

// Ventana principal
class FramePerfectPopup : public Popup {
protected:
    bool setup() override {
        this->setTitle("FramePerfect Alpha");

        auto info = CCLabelBMFont::create(
            "Analyzer coming soon!",
            "goldFont.fnt"
        );

        info->setScale(0.5f);
        info->setPosition(m_mainLayer->getContentSize() / 2);
        m_mainLayer->addChild(info);

        return true;
    }

public:
    static FramePerfectPopup* create() {
        auto ret = new FramePerfectPopup();

        if (ret->init(300.f, 180.f)) {
            ret->autorelease();
            return ret;
        }

        delete ret;
        return nullptr;
    }
};

// Abrir ventana
void openFramePerfect() {
    FramePerfectPopup::create()->show();
}

// Botón del menú principal
class $modify(MyMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        auto menu = this->getChildByID("bottom-menu");

        if (menu) {
            auto sprite = CCSprite::createWithSpriteFrameName(
                "GJ_likeBtn_001.png"
            );

            auto button = CCMenuItemSpriteExtra::create(
                sprite,
                this,
                menu_selector(MyMenuLayer::openFrameWindow)
            );

            menu->addChild(button);
            menu->updateLayout();
        }

        return true;
    }

    void openFrameWindow(CCObject*) {
        openFramePerfect();
    }
};

// Botón del menú de pausa
class $modify(MyPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto sprite = CCSprite::createWithSpriteFrameName(
            "GJ_likeBtn_001.png"
        );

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
    }

    void openFrameWindow(CCObject*) {
        openFramePerfect();
    }
};
