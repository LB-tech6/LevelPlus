// AREDL placements
// Shows a level's AREDL position on its level cell, like "#409 AREDL".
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
#include <Geode/utils/web.hpp>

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

    std::vector<WeakRef<LevelCell>> s_waiting; // cells shown before the lists arrived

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

        // Label every cell that was waiting and still exists.
        for (auto& weak : s_waiting) {
            auto ref = weak.lock();
            if (auto cell = ref.data()) addLabel(cell);
        }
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

    void addLabel(LevelCell* cell) {
        auto level = cell->m_level;
        if (!level || level->m_levelType == GJLevelType::Editor) return;
        if (cell->m_mainLayer->getChildByID("placement-label"_spr)) return;

        bool platformer = level->isPlatformer();
        auto& list = platformer ? s_platformer : s_classic;
        auto it = list.find(level->m_levelID.value());
        if (it == list.end()) return;

        // "#12 AREDL" or "#12/#40 AREDL" for levels with a 2-player version too
        std::string text;
        for (size_t i = 0; i < it->second.size(); i++) {
            if (i) text += '/';
            text += "#" + std::to_string(it->second[i]);
        }
        text += platformer ? " AREPL" : " AREDL";

        bool daily = level->m_dailyID.value() > 0;
        auto label = CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
        label->setAnchorPoint({ 1.f, 0.f });
        label->setPosition({ 346.f, daily ? 6.f : 1.f });
        label->setScale(cell->m_compactView ? 0.45f : 0.6f);
        if (daily) {
            label->setOpacity(152);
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

        startLoading();
        if (listsReady()) addLabel(this);
        else s_waiting.emplace_back(this);
    }
};
