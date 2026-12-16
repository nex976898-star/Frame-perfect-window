
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>

using namespace geode::prelude;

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

