// Level thumbnails
// Shows a level's screenshot from the public Level Thumbnails server
// (levelthumbs.prevter.me, made by cdc and prevter):
//   - on the right side of each level cell (small version), not on daily/weekly cells
//   - as the background of the level page (medium version)
//
// Thumbnails are WebP images. GD can't read WebP by itself, so this mod depends on
// ImagePlus (prevter.imageplus), which teaches CCImage how to decode them.

#include <Geode/Geode.hpp>
#include <Geode/modify/DailyLevelNode.hpp>
#include <Geode/modify/LevelCell.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/utils/web.hpp>

#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>

using namespace geode::prelude;

namespace {
    constexpr const char* API = "https://levelthumbs.prevter.me";

    // Everything is keyed by "levelID/quality", e.g. "128/small".
    std::unordered_map<std::string, Ref<CCTexture2D>> s_textures;  // downloaded
    std::unordered_set<std::string> s_missing;                      // no thumbnail
    std::unordered_map<std::string, std::vector<std::function<void(CCTexture2D*)>>> s_waiting;
    // One holder per download; kept alive so the download isn't cancelled.
    std::unordered_map<std::string, std::unique_ptr<TaskHolder<web::WebResponse>>> s_tasks;

    CCTexture2D* decode(web::WebResponse const& res) {
        if (!res.ok()) return nullptr;
        auto const& bytes = res.data();

        auto image = new CCImage();
        CCTexture2D* texture = nullptr;
        if (image->initWithImageData(const_cast<uint8_t*>(bytes.data()), bytes.size())) {
            texture = new CCTexture2D();
            if (texture->initWithImage(image)) {
                texture->autorelease();
            } else {
                texture->release();
                texture = nullptr;
            }
        }
        image->release();
        return texture;
    }

    // Calls `done` with the texture once it's available (straight away if cached).
    // Never calls it if the level has no thumbnail.
    void getThumbnail(int levelID, std::string const& quality, std::function<void(CCTexture2D*)> done) {
        auto key = fmt::format("{}/{}", levelID, quality);
        if (auto it = s_textures.find(key); it != s_textures.end()) return done(it->second);
        if (s_missing.contains(key)) return;

        s_waiting[key].push_back(std::move(done));
        if (s_tasks.contains(key)) return; // already downloading

        auto& task = s_tasks[key];
        task = std::make_unique<TaskHolder<web::WebResponse>>();
        task->spawn(
            web::WebRequest().get(fmt::format("{}/thumbnail/{}", API, key)),
            [key](web::WebResponse res) {
                auto texture = decode(res);
                if (texture) s_textures[key] = texture;
                else s_missing.insert(key); // 404 = no thumbnail, or couldn't decode

                auto callbacks = std::move(s_waiting[key]);
                s_waiting.erase(key);
                if (texture) for (auto& cb : callbacks) cb(texture);
            }
        );
    }

    // A sprite that covers a w x h area, cropped to it.
    CCNode* makeCoverImage(CCTexture2D* texture, float w, float h) {
        auto stencil = CCLayerColor::create({ 255, 255, 255, 255 }, w, h);
        auto clip = CCClippingNode::create(stencil);
        clip->setContentSize({ w, h });

        auto sprite = CCSprite::createWithTexture(texture);
        auto size = sprite->getContentSize();
        sprite->setScale(std::max(w / size.width, h / size.height));
        sprite->setPosition({ w / 2.f, h / 2.f });
        clip->addChild(sprite);
        return clip;
    }

    // ----- level cells -----

    void showCellThumbnail(LevelCell* cell, CCTexture2D* texture) {
        // Daily/weekly/event cells sit inside a bigger frame, so we skip them.
        if (cell->getUserFlag("no-thumbnail"_spr)) return;
        if (cell->m_mainLayer->getChildByID("thumbnail"_spr)) return;

        float w = cell->m_width;
        float h = cell->m_height;

        // The image covers the right ~45% of the cell, with a slanted left edge
        // (like the Level Thumbnails mod, but a bit wider).
        float startX = w * 0.55f;
        float slant = h * 0.3f;

        // Stencil: a slanted rectangle starting at startX.
        auto stencil = CCLayerColor::create({ 255, 255, 255, 255 }, w, h);
        stencil->setPosition({ startX, 0.f });
        stencil->setSkewX(-15.f);
        auto clip = CCClippingNode::create(stencil);
        clip->setContentSize({ w, h });
        clip->setID("thumbnail"_spr);

        // Image fills the area from (startX - slant) to the right edge.
        float areaW = w - startX + slant;
        auto sprite = CCSprite::createWithTexture(texture);
        auto size = sprite->getContentSize();
        sprite->setScale(std::max(areaW / size.width, h / size.height));
        sprite->setPosition({ w - areaW / 2.f, h / 2.f });
        clip->addChild(sprite);

        // z = -1: above the cell's background colour, below its text and buttons.
        cell->m_mainLayer->addChild(clip, -1);
    }

    // Marks every LevelCell inside `node` so it never gets a thumbnail,
    // and removes any it already has.
    void blockThumbnails(CCNode* node) {
        if (auto cell = typeinfo_cast<LevelCell*>(node)) {
            cell->setUserFlag("no-thumbnail"_spr);
            if (auto thumb = cell->m_mainLayer->getChildByID("thumbnail"_spr)) thumb->removeFromParent();
            return;
        }
        if (!node->getChildren()) return;
        for (auto child : CCArrayExt<CCNode*>(node->getChildren())) blockThumbnails(child);
    }

    // ----- level page -----

    void showPageBackground(LevelInfoLayer* layer, CCTexture2D* texture) {
        if (layer->getChildByID("thumbnail-bg"_spr)) return;

        auto winSize = CCDirector::get()->getWinSize();
        auto image = makeCoverImage(texture, winSize.width, winSize.height);
        image->setID("thumbnail-bg"_spr);

        // Darken it so the buttons and text stay readable.
        image->addChild(CCLayerColor::create({ 0, 0, 0, 120 }, winSize.width, winSize.height));

        // Just in front of GD's own blue background, behind everything else.
        layer->addChild(image, -1);
    }
}

class $modify(ThumbnailLevelCell, LevelCell) {
    void loadFromLevel(GJGameLevel* level) {
        LevelCell::loadFromLevel(level);
        if (!Mod::get()->getSettingValue<bool>("show-thumbnails")) return;
        if (!level || level->m_levelType == GJLevelType::Editor) return;

        int id = level->m_levelID.value();
        if (id <= 0) return;

        getThumbnail(id, "small", [weak = WeakRef<LevelCell>(this), id](CCTexture2D* texture) {
            auto ref = weak.lock();
            auto cell = ref.data();
            // Only if the cell still exists and still shows the same level.
            if (cell && cell->m_level && cell->m_level->m_levelID.value() == id) {
                showCellThumbnail(cell, texture);
            }
        });
    }
};

class $modify(ThumbnailLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;
        if (!Mod::get()->getSettingValue<bool>("thumbnail-background")) return true;
        if (!level || level->m_levelType == GJLevelType::Editor) return true;

        int id = level->m_levelID.value();
        if (id <= 0) return true;

        getThumbnail(id, "medium", [weak = WeakRef<LevelInfoLayer>(this)](CCTexture2D* texture) {
            auto ref = weak.lock();
            if (auto layer = ref.data()) showPageBackground(layer, texture);
        });
        return true;
    }
};

// No thumbnails on the daily/weekly/event screen: the image can't fill that frame properly.
class $modify(ThumbnailDailyLevelNode, DailyLevelNode) {
    bool init(GJGameLevel* level, DailyLevelPage* page, bool isNew) {
        if (!DailyLevelNode::init(level, page, isNew)) return false;
        blockThumbnails(this);
        return true;
    }
};
