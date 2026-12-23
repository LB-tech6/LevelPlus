// Compact lists
// Makes level rows, map pack rows and list-folder rows smaller, with a small
// "AA" button in the bottom-left corner to switch between big and small rows.
//
// How it works:
//   - Levels: GD already has a small level row (type Level4), which it uses inside
//     level lists. When a normal level list is created we ask for that type instead.
//   - Map packs and list folders: GD has no small version, so we make each row
//     shorter and scale down what's inside it.
//
// Idea from Compact Lists by Cvolton. This is a separate implementation.

#include <Geode/Geode.hpp>
#include <Geode/modify/CustomListView.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/modify/LevelCell.hpp>
#include <Geode/modify/LevelListCell.hpp>
#include <Geode/modify/MapPackCell.hpp>

using namespace geode::prelude;

namespace {
    // Height of a small map pack / list row, compared to the normal one.
    constexpr float ROW_SCALE = 0.6f;

    // These describe the list GD is working on right now. They are only set while
    // one of the CustomListView functions below is running.
    bool s_compactList = false;   // is it one of our compact lists?
    bool s_swappedLevel = false;  // did we swap its type from Level to Level4?
    float s_rowScale = 1.f;       // how much to shrink the row being loaded

    // Sets a variable, and puts the old value back at the end of the scope.
    template <class T>
    struct Scoped {
        T& ref;
        T old;
        Scoped(T& r, T value) : ref(r), old(r) { ref = value; }
        ~Scoped() { ref = old; }
    };

    // The original mod does the same job, so stay out of its way if it's on.
    bool otherModLoaded() {
        return Loader::get()->isModLoaded("cvolton.compact_lists");
    }

    bool compactOn() {
        return !otherModLoaded() && Mod::get()->getSettingValue<bool>("compact-lists");
    }

    // Row types we shrink ourselves.
    bool isFolderType(BoomListType type) {
        return type == BoomListType::MapPack || type == BoomListType::LevelList;
    }

    // Shrinks things that sit on the row itself instead of in its main layer
    // (GD puts the map pack difficulty face there).
    void shrinkLooseNodes(TableViewCell* cell, CCNode* parent, float scale) {
        if (!parent) return;
        for (auto node : CCArrayExt<CCNode*>(parent->getChildren())) {
            if (node == cell->m_mainLayer || node == cell->m_backgroundLayer || node == cell->m_deleteMenu) continue;
            if (node->getUserFlag("shrunk"_spr)) continue; // don't shrink it twice
            node->setUserFlag("shrunk"_spr);
            node->setPosition(node->getPosition() * scale);
            node->setScale(node->getScale() * scale);
        }
    }

    // Shrinks everything in a row. The left side stays on the left, and buttons on
    // the right (View) are moved so they still end up at the right edge.
    void shrinkRow(TableViewCell* cell, float scale) {
        auto layer = cell->m_mainLayer;
        float width = cell->m_width;
        float extra = width / scale - width; // space gained on the right by shrinking

        for (auto child : CCArrayExt<CCNode*>(layer->getChildren())) {
            auto menu = typeinfo_cast<CCMenu*>(child);
            if (!menu) continue;
            for (auto button : CCArrayExt<CCNode*>(menu->getChildren())) {
                float x = layer->convertToNodeSpace(menu->convertToWorldSpace(button->getPosition())).x;
                if (x > width * 0.7f && x < width) button->setPositionX(button->getPositionX() + extra);
            }
        }

        layer->setAnchorPoint({ 0.f, 0.f });
        layer->setScale(scale);
        shrinkLooseNodes(cell, cell, scale);
        shrinkLooseNodes(cell, cell->m_backgroundLayer, scale);
        if (cell->m_backgroundLayer) cell->m_backgroundLayer->setContentSize({ width, cell->m_height });
    }

    // Loads a row as if it had its normal height, then shrinks it to fit.
    template <class F>
    void loadShrunk(TableViewCell* cell, float scale, F&& load) {
        if (scale >= 1.f) return load();
        cell->m_mainLayer->setScale(1.f);
        float height = cell->m_height;
        cell->m_height = height / scale;
        load();
        cell->m_height = height;
        shrinkRow(cell, scale);
    }
}

// ---------------------------------------------------------------------------
// Hook 1: the list itself (row type and row height)
// ---------------------------------------------------------------------------

class $modify(CompactListView, CustomListView) {
    struct Fields {
        bool m_compact = false;
        bool m_swappedLevel = false;
    };

    static CustomListView* create(
        CCArray* entries, TableViewCellDelegate* delegate, float height, float width,
        int page, BoomListType type, float y
    ) {
        bool swap = compactOn() && type == BoomListType::Level;
        bool compact = swap || (compactOn() && isFolderType(type));
        if (swap) type = BoomListType::Level4;

        Scoped a(s_compactList, compact);
        Scoped b(s_swappedLevel, swap);
        auto ret = CustomListView::create(entries, delegate, height, width, page, type, y);
        if (ret) {
            // Remember it, because rows can also be created later while scrolling.
            auto fields = static_cast<CompactListView*>(ret)->m_fields.self();
            fields->m_compact = compact;
            fields->m_swappedLevel = swap;
        }
        return ret;
    }

    static float getCellHeight(BoomListType type) {
        float height = CustomListView::getCellHeight(type);
        return s_compactList && isFolderType(type) ? height * ROW_SCALE : height;
    }

    TableViewCell* getListCell(char const* identifier) {
        Scoped a(s_compactList, s_compactList || m_fields->m_compact);
        return CustomListView::getListCell(identifier);
    }

    void loadCell(TableViewCell* cell, int index) {
        Scoped a(s_compactList, s_compactList || m_fields->m_compact);
        Scoped b(s_swappedLevel, s_swappedLevel || m_fields->m_swappedLevel);

        float scale = 1.f;
        if (s_compactList && isFolderType(m_type) && m_itemSeparation > 0.f) {
            Scoped c(s_compactList, false); // so we get the normal height
            float normal = CompactListView::getCellHeight(m_type);
            if (m_itemSeparation < normal - 1.f) {
                scale = m_itemSeparation / normal;
                cell->m_height = m_itemSeparation;
            }
        }
        Scoped d(s_rowScale, scale);
        CustomListView::loadCell(cell, index);
    }

    // Used by "select all". GD only updates the checkboxes for normal level lists.
    void reloadAll() {
        auto type = m_type;
        if (m_fields->m_swappedLevel) m_type = BoomListType::Level;
        CustomListView::reloadAll();
        m_type = type;
    }
};

// ---------------------------------------------------------------------------
// Hook 2: small level rows
// ---------------------------------------------------------------------------

class $modify(CompactLevelCell, LevelCell) {
    struct Fields {
        bool m_swapped = false;
    };

    void loadCustomLevelCell() {
        if (s_swappedLevel) {
            m_fields->m_swapped = true;
            m_compactNoIndex = true; // no "1, 2, 3..." numbers, those are for level lists
        }
        LevelCell::loadCustomLevelCell();
        if (!m_fields->m_swapped) return;

        // Small rows don't have the checkbox used to select saved levels, so add it.
        if (m_level && m_level->m_localOrSaved && !m_toggler && m_button && m_button->getParent()) {
            m_toggler = CCMenuItemToggler::createWithStandardSprites(
                this, menu_selector(LevelCell::onToggle), 0.6f
            );
            m_toggler->setPosition(m_button->getPosition() - CCPoint{ 42.f, 0.f });
            m_toggler->toggle(m_level->m_selected);
            m_button->getParent()->addChild(m_toggler);
        }
    }

    // The View button acts differently in level lists, so pretend to be a normal row.
    void onClick(CCObject* sender) {
        if (!m_fields->m_swapped) return LevelCell::onClick(sender);

        Ref<LevelCell> keepAlive(this);
        auto type = m_listType;
        m_listType = BoomListType::Level;
        LevelCell::onClick(sender);
        m_listType = type;
    }
};

// ---------------------------------------------------------------------------
// Hooks 3 and 4: small map pack and list-folder rows
// The scale is remembered because GD reloads a map pack row when you claim it.
// ---------------------------------------------------------------------------

class $modify(CompactMapPackCell, MapPackCell) {
    struct Fields {
        float m_scale = 1.f;
    };

    // Run after other mods, so anything they add to the row gets shrunk too.
    static void onModify(auto& self) {
        (void)self.setHookPriority("MapPackCell::loadFromMapPack", Priority::VeryLatePost);
    }

    void loadFromMapPack(GJMapPack* pack) {
        if (s_rowScale < 1.f) m_fields->m_scale = s_rowScale;
        loadShrunk(this, m_fields->m_scale, [&] { MapPackCell::loadFromMapPack(pack); });
    }
};

class $modify(CompactLevelListCell, LevelListCell) {
    struct Fields {
        float m_scale = 1.f;
    };

    // Run after other mods, so anything they add to the row gets shrunk too.
    static void onModify(auto& self) {
        (void)self.setHookPriority("LevelListCell::loadFromList", Priority::VeryLatePost);
    }

    void loadFromList(GJLevelList* list) {
        if (s_rowScale < 1.f) m_fields->m_scale = s_rowScale;
        loadShrunk(this, m_fields->m_scale, [&] { LevelListCell::loadFromList(list); });
    }
};

// ---------------------------------------------------------------------------
// Hook 5: the AA button, bottom-left
// ---------------------------------------------------------------------------

class $modify(CompactBrowser, LevelBrowserLayer) {
    struct Fields {
        CCSprite* m_icon = nullptr;
        bool m_shownCompact = false; // what the list on screen was built with
    };

    bool init(GJSearchObject* search) {
        if (!LevelBrowserLayer::init(search)) return false;
        if (!search || otherModLoaded()) return true;

        // These screens don't have any rows that we change.
        auto type = search->m_searchType;
        if (type == SearchType::Users || type == SearchType::MyLevels || type == SearchType::SmartTemplates) {
            return true;
        }

        auto icon = CCSprite::createWithSpriteFrameName("GJ_smallModeIcon_001.png");
        if (!icon) return true;
        auto button = CCMenuItemSpriteExtra::create(icon, this, menu_selector(CompactBrowser::onCompactToggle));
        button->setID("compact-button"_spr);

        // With Node IDs installed there is a column above the (i) button that other
        // mods use too, so join it. Otherwise use our own spot just above the (i).
        auto menu = this->getChildByID("info-menu");
        if (menu && menu->getLayout()) {
            button->setZOrder(-1);
            menu->addChild(button);
            menu->updateLayout();
        } else {
            auto own = CCMenu::create();
            own->setPosition({ 30.f, 60.f });
            own->setID("compact-menu"_spr);
            own->addChild(button);
            this->addChild(own, 10);
        }

        this->clearSpaceFor(button);

        m_fields->m_icon = icon;
        m_fields->m_shownCompact = compactOn();
        this->updateCompactIcon();
        return true;
    }

    // Moves up any button that our button would overlap (the heart on Saved Levels).
    void clearSpaceFor(CCMenuItemSpriteExtra* ours) {
        auto worldRect = [](CCNode* node) {
            auto box = node->boundingBox();
            auto parent = node->getParent();
            auto low = parent->convertToWorldSpace(box.origin);
            auto high = parent->convertToWorldSpace(box.origin + box.size);
            return CCRect{ low.x, low.y, high.x - low.x, high.y - low.y };
        };
        auto mine = worldRect(ours);

        for (auto child : CCArrayExt<CCNode*>(this->getChildren())) {
            auto menu = typeinfo_cast<CCMenu*>(child);
            if (!menu || menu == ours->getParent()) continue;
            for (auto item : CCArrayExt<CCNode*>(menu->getChildren())) {
                if (!item->isVisible()) continue;
                auto rect = worldRect(item);
                if (!rect.intersectsRect(mine)) continue;
                item->setPositionY(item->getPositionY() + mine.getMaxY() + 4.f - rect.getMinY());
            }
        }
    }

    // Bright = small rows on, dark = off.
    void updateCompactIcon() {
        m_fields->m_icon->setColor(compactOn() ? ccColor3B{ 255, 255, 255 } : ccColor3B{ 125, 125, 125 });
    }

    void refreshCompact() {
        m_fields->m_shownCompact = compactOn();
        this->updateCompactIcon();
        this->loadPage(m_searchObject);
    }

    void onCompactToggle(CCObject*) {
        Mod::get()->setSettingValue<bool>("compact-lists", !Mod::get()->getSettingValue<bool>("compact-lists"));
        this->refreshCompact();
    }

    // If it was switched on another screen, update this one when you come back to it.
    void onEnter() {
        LevelBrowserLayer::onEnter();
        if (m_fields->m_icon && m_fields->m_shownCompact != compactOn()) this->refreshCompact();
    }
};
