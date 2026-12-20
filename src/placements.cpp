// AREDL placements
// Shows a level's AREDL position on its level cell ("#409 AREDL") and inside the level page.
// Classic levels use the AREDL list, platformer levels use the AREDL platformer list (AREPL).
//
// How it works:
//   1. The first time a level cell appears, we download both full lists once
//      (api.aredl.net/v2/api/aredl/levels and /arepl/levels) and store
//      level ID -> positions in two maps.
//   2. Every level cell looks its level ID up in the right map and adds a label.
//   3. Cells that appear before the download finishes are remembered (weakly,
//      so we don't crash if they're deleted) and get their label once it arrives.
//
// Label style copied from Integrated Demonlist by hiimjasmine00 (MIT licence).

#include <Geode/Geode.hpp>
#include <Geode/modify/LevelCell.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/utils/web.hpp>

#include <functional>
#include <unordered_map>

using namespace geode::prelude;

namespace {
    // level ID -> list positions (a level can have 2: normal and 2-player version)
    std::unordered_map<int, std::vector<int>> s_classic;
    std::unordered_map<int, std::vector<int>> s_platformer;

    bool s_started = false;
    int s_finished = 0; // how many of the 2 lists have finished downloading

    TaskHolder<web::WebResponse> s_classicTask;
    TaskHolder<web::WebResponse> s_platformerTask;

    // Things shown before the lists arrived; each one adds its label once they do.
    std::vector<std::function<void()>> s_waiting;

    bool listsReady() { return s_finished >= 2; }

    void parseList(web::WebResponse const& res, std::unordered_map<int, std::vector<int>>& out) {
        if (!res.ok()) return;
        auto json = res.json();
        if (!json.isOk()) return;
        auto arr = std::move(json).unwrap().asArray();
        if (!arr.isOk()) return;

        for (auto& level : arr.unwrap()) {
            auto status = level.get<std::string>("status");
            if (status.isOk() && status.unwrap() == "Legacy") continue;

            auto id = level.get<int>("level_id");
            auto position = level.get<int>("position");
            if (!id.isOk() || !position.isOk()) continue;

            out[id.unwrap()].push_back(position.unwrap());
        }
        for (auto& [id, positions] : out) std::sort(positions.begin(), positions.end());
    }

    void addLabel(LevelCell* cell);

    void onListFinished() {
        s_finished++;
        if (!listsReady()) return;

        for (auto& callback : s_waiting) callback();
        s_waiting.clear();
    }

    void startLoading() {
        if (s_started) return;
        s_started = true;

        s_classicTask.spawn(
            web::WebRequest().get("https://api.aredl.net/v2/api/aredl/levels"),
            [](web::WebResponse res) {
                parseList(res, s_classic);
                onListFinished();
            }
        );
        s_platformerTask.spawn(
            web::WebRequest().get("https://api.aredl.net/v2/api/arepl/levels"),
            [](web::WebResponse res) {
                parseList(res, s_platformer);
                onListFinished();
            }
        );
    }

    // Positions for a level, or nullptr if it isn't on the list.
    std::vector<int> const* findPositions(GJGameLevel* level) {
        auto& list = level->isPlatformer() ? s_platformer : s_classic;
        auto it = list.find(level->m_levelID.value());
        return it == list.end() ? nullptr : &it->second;
    }

    // Runs `fn` now if the lists are loaded, otherwise when they arrive
    // (only if `node` still exists by then).
    template <class T>
    void whenReady(T* node, std::function<void(T*)> fn) {
        startLoading();
        if (listsReady()) return fn(node);
        s_waiting.push_back([weak = WeakRef<T>(node), fn]() {
            auto ref = weak.lock();
            if (auto n = ref.data()) fn(n);
        });
    }

    void addLabel(LevelCell* cell) {
        auto level = cell->m_level;
        if (!level || level->m_levelType == GJLevelType::Editor) return;
        if (cell->m_mainLayer->getChildByID("placement-label"_spr)) return;

        bool platformer = level->isPlatformer();
        auto positions = findPositions(level);
        if (!positions) return;

        // "#12 AREDL" or "#12/#40 AREDL" for levels with a 2-player version too
        std::string text;
        for (size_t i = 0; i < positions->size(); i++) {
            if (i) text += '/';
            text += "#" + std::to_string((*positions)[i]);
        }
        text += platformer ? " AREPL" : " AREDL";

        bool daily = level->m_dailyID.value() > 0;
        auto label = CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
        label->setAnchorPoint({ 1.f, 0.f });
        label->setPosition({ 346.f, daily ? 6.f : 1.f });
        label->setScale(cell->m_compactView ? 0.45f : 0.6f);
        if (daily) {
            label->setOpacity(152);
        } else if (Mod::get()->getSettingValue<bool>("show-thumbnails")) {
            label->setOpacity(200); // white, so it shows on top of thumbnails
        } else {
            label->setColor({ 51, 51, 51 });
            label->setOpacity(200);
        }
        label->setID("placement-label"_spr);
        cell->m_mainLayer->addChild(label);
    }
}

class $modify(PlacementLevelCell, LevelCell) {
    void loadFromLevel(GJGameLevel* level) {
        LevelCell::loadFromLevel(level);
        if (!Mod::get()->getSettingValue<bool>("show-placements")) return;

        whenReady<LevelCell>(this, [](LevelCell* cell) { addLabel(cell); });
    }
};

// ---------------------------------------------------------------------------
// Inside the level (the page you get after pressing View):
// a demon icon with "#409" next to it, and "AREDL"/"AREPL" underneath,
// on the left of the difficulty face (same spot GDUtils uses).
// ---------------------------------------------------------------------------

class $modify(PlacementLevelInfoLayer, LevelInfoLayer) {
    static float scaleFor(int position) {
        if (position < 10) return 0.5f;
        if (position < 100) return 0.4f;
        if (position < 1000) return 0.3f;
        return 0.2f;
    }

    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (!Mod::get()->getSettingValue<bool>("show-placements")) return true;
        if (level->m_demon.value() <= 0) return true;

        whenReady<LevelInfoLayer>(this, [](LevelInfoLayer* layer) {
            auto level = layer->m_level;
            if (!level || layer->getChildByID("placement-pos"_spr)) return;
            auto positions = findPositions(level);
            if (!positions || positions->empty()) return;

            int position = positions->front();
            auto winSize = CCDirector::get()->getWinSize();
            float y = level->m_coins > 0 ? winSize.height / 2.f : winSize.height / 2.f + 18.f;

            auto icon = CCSprite::createWithSpriteFrameName("diffIcon_06_btn_001.png");
            if (icon) {
                icon->setPosition({ winSize.width / 2.f - 85.f, y });
                icon->setScale(0.5f);
                icon->setID("placement-icon"_spr);
                layer->addChild(icon);
            }

            auto label = CCLabelBMFont::create(("#" + std::to_string(position)).c_str(), "bigFont.fnt");
            label->setPosition({ winSize.width / 2.f - 107.f, y });
            label->setScale(scaleFor(position));
            label->setID("placement-pos"_spr);
            layer->addChild(label);

            auto listName = CCLabelBMFont::create(level->isPlatformer() ? "AREPL" : "AREDL", "goldFont.fnt");
            listName->setPosition({ winSize.width / 2.f - 96.f, y - 12.f });
            listName->setScale(0.3f);
            listName->setID("placement-list"_spr);
            layer->addChild(listName);
        });
        return true;
    }
};
