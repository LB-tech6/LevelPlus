// Level thumbnails
// Shows a level's screenshot behind its level cell, using the public
// Level Thumbnails server (levelthumbs.prevter.me, made by cdc and prevter).
//
// Thumbnails are WebP images. GD can't read WebP by itself, so this mod depends on
// ImagePlus (prevter.imageplus), which teaches CCImage how to decode them.
//
// Flow: cell appears -> we download /thumbnail/{id}/small once -> turn it into a
// texture (kept in memory) -> put it in every cell showing that level.

#include <Geode/Geode.hpp>
#include <Geode/modify/LevelCell.hpp>
#include <Geode/utils/web.hpp>

#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>

using namespace geode::prelude;

namespace {
    constexpr const char* API = "https://levelthumbs.prevter.me";

    std::unordered_map<int, Ref<CCTexture2D>> s_textures;  // downloaded thumbnails
    std::unordered_set<int> s_missing;                      // levels with no thumbnail
    std::unordered_map<int, std::vector<WeakRef<LevelCell>>> s_waiting; // cells waiting per level
    // One holder per download; kept alive so the download isn't cancelled.
    std::unordered_map<int, std::unique_ptr<TaskHolder<web::WebResponse>>> s_tasks;

    void showThumbnail(LevelCell* cell, CCTexture2D* texture) {
        if (cell->m_mainLayer->getChildByID("thumbnail"_spr)) return;

        float w = cell->m_width;
        float h = cell->m_height;

        // Clip the image to the cell's shape.
        auto stencil = CCLayerColor::create({ 255, 255, 255, 255 }, w, h);
        auto clip = CCClippingNode::create(stencil);
        clip->setContentSize({ w, h });
        clip->setID("thumbnail"_spr);

        // Scale the image so it covers the whole cell.
        auto sprite = CCSprite::createWithTexture(texture);
        auto size = sprite->getContentSize();
        sprite->setScale(std::max(w / size.width, h / size.height));
        sprite->setPosition({ w / 2.f, h / 2.f });
        clip->addChild(sprite);

        // Dark fade from the left so the level name and stats stay readable.
        auto fade = CCLayerGradient::create({ 0, 0, 0, 210 }, { 0, 0, 0, 70 }, { 1.f, 0.f });
        fade->setContentSize({ w, h });
        clip->addChild(fade);

        // z = -1: above the cell's background colour, below its text and buttons.
        cell->m_mainLayer->addChild(clip, -1);
    }

    void onDownloaded(int levelID, web::WebResponse const& res) {
        CCTexture2D* texture = nullptr;

        if (res.ok()) {
            auto const& bytes = res.data();
            auto image = new CCImage();
            if (image->initWithImageData(const_cast<uint8_t*>(bytes.data()), bytes.size())) {
                texture = new CCTexture2D();
                if (texture->initWithImage(image)) {
                    texture->autorelease();
                    s_textures[levelID] = texture;
                } else {
                    texture->release();
                    texture = nullptr;
                }
            }
            image->release();
        }
        if (!texture) s_missing.insert(levelID); // 404 = no thumbnail, or couldn't decode

        auto waiting = std::move(s_waiting[levelID]);
        s_waiting.erase(levelID);
        if (!texture) return;

        for (auto& weak : waiting) {
            auto ref = weak.lock();
            auto cell = ref.data();
            // Only if the cell still exists and still shows the same level.
            if (cell && cell->m_level && cell->m_level->m_levelID.value() == levelID) {
                showThumbnail(cell, texture);
            }
        }
    }

    void requestThumbnail(LevelCell* cell, int levelID) {
        if (auto it = s_textures.find(levelID); it != s_textures.end()) {
            return showThumbnail(cell, it->second);
        }
        if (s_missing.contains(levelID)) return;

        s_waiting[levelID].emplace_back(cell);
        if (s_tasks.contains(levelID)) return; // already downloading

        auto& task = s_tasks[levelID];
        task = std::make_unique<TaskHolder<web::WebResponse>>();
        task->spawn(
            web::WebRequest().get(fmt::format("{}/thumbnail/{}/small", API, levelID)),
            [levelID](web::WebResponse res) { onDownloaded(levelID, res); }
        );
    }
}

class $modify(ThumbnailLevelCell, LevelCell) {
    void loadFromLevel(GJGameLevel* level) {
        LevelCell::loadFromLevel(level);
        if (!Mod::get()->getSettingValue<bool>("show-thumbnails")) return;
        if (!level || level->m_levelType == GJLevelType::Editor) return;

        int id = level->m_levelID.value();
        if (id > 0) requestThumbnail(this, id);
    }
};
