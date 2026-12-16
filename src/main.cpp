
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>

using namespace geode::prelude;

// BOTON DEL MENU PRINCIPAL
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
        FLAlertLayer::create(
            "Frame Perfect Window",
            "The analyzer is coming soon!",
            "OK"
        )->show();
    }
};

// BOTON DEL MENU DE PAUSA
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
        else {
            auto newMenu = CCMenu::create();
            newMenu->addChild(button);

            auto winSize = CCDirector::get()->getWinSize();
            newMenu->setPosition(
                winSize.width - 40.f,
                winSize.height - 40.f
            );

            this->addChild(newMenu);
        }
    }

    void openFrameWindow(CCObject*) {
        FLAlertLayer::create(
            "Frame Perfect Window",
            "The analyzer is coming soon!",
            "OK"
        )->show();
    }
};


