// Saved Level Reorder
// Adds a round pen button to the Saved Levels screen. In edit mode every level
// gets a drag handle (where the View button was). Drag the handle to move the
// level; touches anywhere else still scroll the list as normal.
//
// How it works, in short:
//   1. We store our own order (a list of level IDs) per folder in the mod's save data.
//   2. We hook GameLevelManager::getSavedLevels so the game gets the levels back
//      already sorted in that order. Paging, folders and filters then just work.
//   3. A DragController layer grabs touches that start on a handle (before the
//      list can), moves the cell with your finger, and on release saves the new order.

#include <Geode/Geode.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/modify/LevelCell.hpp>

#include <algorithm>
#include <sstream>
#include <unordered_map>

using namespace geode::prelude;

// True while the saved-levels screen is in edit mode.
static bool s_editMode = false;

// ---------------------------------------------------------------------------
// Saving / loading the custom order
// Stored as a comma-separated string of level IDs, e.g. "123,456,789".
// Key is per folder: "order-0" = all levels, "order-12" = folder 12, etc.
// ---------------------------------------------------------------------------

static std::string orderKey(int folder) {
    return "order-" + std::to_string(folder);
}

static std::vector<int> loadOrder(int folder) {
    std::vector<int> ids;
    std::stringstream ss(Mod::get()->getSavedValue<std::string>(orderKey(folder), ""));
    std::string part;
    while (std::getline(ss, part, ',')) {
        if (!part.empty()) ids.push_back(std::atoi(part.c_str()));
    }
    return ids;
}

static void saveOrder(int folder, std::vector<int> const& ids) {
    std::string s;
    for (size_t i = 0; i < ids.size(); i++) {
        if (i) s += ',';
        s += std::to_string(ids[i]);
    }
    Mod::get()->setSavedValue(orderKey(folder), s);
}

// Returns a new array sorted by our saved order.
// Levels we have never seen (newly saved ones) go at the top, in the game's order.
static CCArray* applyOrder(CCArray* levels, int folder) {
    if (!levels) return levels;

    auto order = loadOrder(folder);
    if (order.empty()) return levels;

    std::unordered_map<int, size_t> rank;
    for (size_t i = 0; i < order.size(); i++) rank[order[i]] = i;

    std::vector<GJGameLevel*> unknown, known;
    for (auto level : CCArrayExt<GJGameLevel*>(levels)) {
        if (rank.contains(level->m_levelID.value())) known.push_back(level);
        else unknown.push_back(level);
    }
    std::stable_sort(known.begin(), known.end(), [&](GJGameLevel* a, GJGameLevel* b) {
        return rank[a->m_levelID.value()] < rank[b->m_levelID.value()];
    });

    auto out = CCArray::create();
    for (auto l : unknown) out->addObject(l);
    for (auto l : known) out->addObject(l);
    return out;
}

// ---------------------------------------------------------------------------
// Hook 1: make the game receive saved levels in our order
// ---------------------------------------------------------------------------

class $modify(ReorderGameLevelManager, GameLevelManager) {
    CCArray* getSavedLevels(bool favorite, int folder) {
        return applyOrder(GameLevelManager::getSavedLevels(favorite, folder), folder);
    }
};

// Moves `movedID` so it sits just before (or after) `targetID` in the full folder list.
// Working with IDs instead of indexes means it still works with search filters on.
static void moveSavedLevel(int folder, int movedID, int targetID, bool after) {
    // Already sorted by our hook above.
    auto all = GameLevelManager::get()->getSavedLevels(false, folder);

    std::vector<int> ids;
    for (auto l : CCArrayExt<GJGameLevel*>(all)) ids.push_back(l->m_levelID.value());

    auto it = std::find(ids.begin(), ids.end(), movedID);
    if (it == ids.end()) return;
    ids.erase(it);

    auto target = std::find(ids.begin(), ids.end(), targetID);
    if (target == ids.end()) return;
    if (after) ++target;
    ids.insert(target, movedID);

    saveOrder(folder, ids);
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static TableView* getTable(LevelBrowserLayer* browser) {
    if (!browser->m_list || !browser->m_list->m_listView) return nullptr;
    return browser->m_list->m_listView->m_tableView;
}

// Reloads the current page but keeps you scrolled to the same place.
static void reloadKeepingScroll(LevelBrowserLayer* browser) {
    float y = 0.f;
    bool hadTable = false;
    if (auto tv = getTable(browser)) {
        y = tv->m_contentLayer->getPositionY();
        hadTable = true;
    }

    browser->loadPage(browser->m_searchObject);

    if (hadTable) {
        if (auto tv = getTable(browser)) {
            float viewH = tv->getContentSize().height;
            float contentH = tv->m_contentLayer->getContentSize().height;
            if (contentH > viewH) {
                tv->m_contentLayer->setPositionY(std::clamp(y, viewH - contentH, 0.f));
            }
        }
    }
}

// The ≡ drag handle: a dark box with three white bars.
static CCNode* makeHandle() {
    auto node = CCNode::create();
    node->setContentSize({ 40.f, 34.f });
    node->setAnchorPoint({ 0.5f, 0.5f });
    node->setID("drag-handle"_spr);

    node->addChild(CCLayerColor::create({ 0, 0, 0, 90 }, 40.f, 34.f));
    for (int i = 0; i < 3; i++) {
        auto bar = CCLayerColor::create({ 255, 255, 255, 220 }, 24.f, 3.f);
        bar->setPosition({ 8.f, 10.f + i * 6.f });
        node->addChild(bar);
    }
    return node;
}

// ---------------------------------------------------------------------------
// Hook 2: add the handle to each level cell while in edit mode
// ---------------------------------------------------------------------------

class $modify(ReorderLevelCell, LevelCell) {
    void loadFromLevel(GJGameLevel* level) {
        LevelCell::loadFromLevel(level);
        if (!s_editMode) return;

        // Hide the View button so you can't open a level by accident while editing.
        if (m_button) {
            m_button->setVisible(false);
            m_button->setEnabled(false);
        }

        auto handle = makeHandle();
        handle->setPosition({ m_width - 40.f, m_height / 2.f });
        m_mainLayer->addChild(handle, 10);
    }
};

// ---------------------------------------------------------------------------
// The drag logic
// ---------------------------------------------------------------------------

class DragController : public CCLayer {
public:
    LevelBrowserLayer* m_browser = nullptr;
    LevelCell* m_dragCell = nullptr;
    CCPoint m_touchWorld;       // latest finger position (screen space)
    float m_touchStartY = 0.f;  // finger y when the drag started (list content space)
    float m_cellStartY = 0.f;   // cell y when the drag started
    int m_oldZ = 0;

    int m_oldIdx = 0;           // where the dragged level started on this page
    int m_targetIdx = 0;        // where it would land if you let go now
    float m_rowH = 0.f;         // height of one row
    std::unordered_map<LevelCell*, float> m_baseY; // resting y of the other cells

    static constexpr int DODGE_TAG = 7701;

    static DragController* create(LevelBrowserLayer* browser) {
        auto ret = new DragController();
        if (ret->init(browser)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool init(LevelBrowserLayer* browser) {
        if (!CCLayer::init()) return false;
        m_browser = browser;
        this->setTouchEnabled(true);
        this->scheduleUpdate();
        return true;
    }

    // Priority -129 runs before menus (-128) and the list, and `true` = swallow,
    // so a touch we accept never reaches the list (= no scrolling).
    void registerWithTouchDispatcher() override {
        CCTouchDispatcher::get()->addTargetedDelegate(this, -129, true);
    }

    CCArray* entries() { return m_browser->m_list->m_listView->m_entries; }

    bool touchInsideList(TableView* tv, CCPoint world) {
        auto bottomLeft = tv->convertToWorldSpace({ 0.f, 0.f });
        auto topRight = tv->convertToWorldSpace(tv->getContentSize());
        return world.x >= bottomLeft.x && world.x <= topRight.x &&
               world.y >= bottomLeft.y && world.y <= topRight.y;
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent*) override {
        if (!s_editMode || m_dragCell) return false;
        auto tv = getTable(m_browser);
        if (!tv) return false;

        auto world = touch->getLocation();
        if (!touchInsideList(tv, world)) return false;

        for (auto node : CCArrayExt<CCNode*>(tv->m_cellArray)) {
            auto cell = typeinfo_cast<LevelCell*>(node);
            if (!cell || !cell->m_level) continue;
            auto handle = cell->m_mainLayer->getChildByID("drag-handle"_spr);
            if (!handle) continue;

            auto local = handle->getParent()->convertToNodeSpace(world);
            if (handle->boundingBox().containsPoint(local)) {
                return startDrag(cell, world); // true = claim the touch
            }
        }
        return false; // not on a handle: let the list scroll normally
    }

    void ccTouchMoved(CCTouch* touch, CCEvent*) override {
        m_touchWorld = touch->getLocation();
        followFinger();
    }

    void ccTouchEnded(CCTouch*, CCEvent*) override { drop(); }
    void ccTouchCancelled(CCTouch*, CCEvent*) override { drop(); }

    bool startDrag(LevelCell* cell, CCPoint world) {
        auto idx = entries()->indexOfObject(cell->m_level);
        if (idx == CC_INVALID_INDEX) return false;

        auto listView = m_browser->m_list->m_listView;
        m_rowH = listView->m_itemSeparation > 0.f ? listView->m_itemSeparation : cell->m_height;
        m_oldIdx = m_targetIdx = static_cast<int>(idx);

        m_dragCell = cell;
        m_touchWorld = world;
        auto content = cell->getParent();
        m_touchStartY = content->convertToNodeSpace(world).y;
        m_cellStartY = cell->getPositionY();
        m_oldZ = cell->getZOrder();
        content->reorderChild(cell, 1000); // draw on top of the other cells

        m_baseY.clear();
        rememberCells();
        return true;
    }

    // Store the resting position of every visible cell (except the dragged one).
    // Called again while dragging in case the list creates new cells as it scrolls.
    void rememberCells() {
        auto tv = getTable(m_browser);
        if (!tv) return;
        for (auto node : CCArrayExt<CCNode*>(tv->m_cellArray)) {
            auto cell = typeinfo_cast<LevelCell*>(node);
            if (!cell || cell == m_dragCell || m_baseY.contains(cell)) continue;
            m_baseY[cell] = cell->getPositionY();
        }
    }

    int computeTarget() {
        int shift = static_cast<int>(std::round((m_dragCell->getPositionY() - m_cellStartY) / m_rowH));
        return std::clamp(m_oldIdx - shift, 0, static_cast<int>(entries()->count()) - 1);
    }

    // Slide the other cells out of the way so the gap shows where the level will land.
    void updateDodge() {
        rememberCells();
        for (auto& [cell, baseY] : m_baseY) {
            auto idx = static_cast<int>(entries()->indexOfObject(cell->m_level));
            float offset = 0.f;
            if (m_oldIdx < idx && idx <= m_targetIdx) offset = m_rowH;        // move up one row
            else if (m_targetIdx <= idx && idx < m_oldIdx) offset = -m_rowH;  // move down one row
            slideTo(cell, baseY + offset);
        }
    }

    void slideTo(CCNode* cell, float y) {
        cell->stopActionByTag(DODGE_TAG);
        auto action = CCEaseOut::create(CCMoveTo::create(0.15f, { cell->getPositionX(), y }), 2.f);
        action->setTag(DODGE_TAG);
        cell->runAction(action);
    }

    void followFinger() {
        if (!m_dragCell) return;
        auto content = m_dragCell->getParent();
        float y = content->convertToNodeSpace(m_touchWorld).y;
        m_dragCell->setPositionY(m_cellStartY + (y - m_touchStartY));

        int target = computeTarget();
        if (target != m_targetIdx) {
            m_targetIdx = target;
            updateDodge();
        }
    }

    // Runs every frame: scroll the list when you hold the cell near the top/bottom edge.
    void update(float dt) override {
        if (!m_dragCell) return;
        auto tv = getTable(m_browser);
        if (!tv) return;

        auto content = tv->m_contentLayer;
        float viewH = tv->getContentSize().height;
        float contentH = content->getContentSize().height;
        if (contentH <= viewH) return;

        float bottom = tv->convertToWorldSpace({ 0.f, 0.f }).y;
        float top = tv->convertToWorldSpace({ 0.f, viewH }).y;
        float speed = 300.f * dt;
        float y = content->getPositionY();

        if (m_touchWorld.y > top - 30.f) y -= speed;          // show higher levels
        else if (m_touchWorld.y < bottom + 30.f) y += speed;  // show lower levels
        else return;

        content->setPositionY(std::clamp(y, viewH - contentH, 0.f));
        followFinger(); // keep the cell under the finger while the list moves
    }

    void drop() {
        auto cell = m_dragCell;
        m_dragCell = nullptr;
        if (!cell) return;

        int newIdx = m_targetIdx;
        if (newIdx == m_oldIdx) {
            // Dropped back in place: slide everything back.
            slideTo(cell, m_cellStartY);
            cell->getParent()->reorderChild(cell, m_oldZ);
            for (auto& [other, baseY] : m_baseY) slideTo(other, baseY);
            m_baseY.clear();
            return;
        }
        m_baseY.clear();

        auto target = static_cast<GJGameLevel*>(entries()->objectAtIndex(newIdx));
        moveSavedLevel(
            m_browser->m_searchObject->m_folder,
            cell->m_level->m_levelID.value(),
            target->m_levelID.value(),
            newIdx > m_oldIdx
        );
        reloadKeepingScroll(m_browser);
    }
};

// ---------------------------------------------------------------------------
// Hook 3: the Edit button on the saved levels screen
// ---------------------------------------------------------------------------

class $modify(ReorderBrowser, LevelBrowserLayer) {
    bool init(GJSearchObject* searchObject) {
        s_editMode = false;
        if (!LevelBrowserLayer::init(searchObject)) return false;
        if (searchObject->m_searchType != SearchType::SavedLevels) return true;

        auto winSize = CCDirector::get()->getWinSize();

        // Round pen button, bottom-right, just above the book button.
        auto menu = CCMenu::create();
        menu->setPosition({ winSize.width - 25.f, 121.f });
        menu->setID("reorder-menu"_spr);
        this->addChild(menu, 10);

        // Two looks for the same button: green = off, cyan = editing.
        // CCMenuItemToggler swaps between them each time it's pressed.
        auto makeSprite = [](CircleBaseColor color) {
            auto spr = CircleButtonSprite::createWithSprite("pen.png"_spr, 1.f, color);
            spr->setScale(34.f / spr->getContentWidth()); // same size as the book button
            return spr;
        };
        auto toggler = CCMenuItemToggler::create(
            makeSprite(CircleBaseColor::Green), makeSprite(CircleBaseColor::Cyan),
            this, menu_selector(ReorderBrowser::onEditToggle)
        );
        toggler->setID("edit-button"_spr);
        menu->addChild(toggler);

        this->addChild(DragController::create(this), 100);
        return true;
    }

    void onEditToggle(CCObject*) {
        s_editMode = !s_editMode;
        reloadKeepingScroll(this); // rebuild cells with/without handles
    }

    void onBack(CCObject* sender) {
        s_editMode = false;
        LevelBrowserLayer::onBack(sender);
    }
};
