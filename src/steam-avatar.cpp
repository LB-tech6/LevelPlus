// Steam avatar
// Shows your Steam profile picture inside the round profile button on the main menu.
//
// How it works:
//   1. Steam writes the signed-in account's ID to the Windows registry. We read it.
//   2. Steam keeps a copy of that account's picture on disk, so we show that first.
//   3. We then ask steamcommunity.com for the current picture and swap to it.
// If any step fails, the previous picture (or GD's normal icon) just stays.
//
// Windows only: other platforms have no Steam to read from.

#include <Geode/Geode.hpp>

#ifdef GEODE_IS_WINDOWS

#include <Geode/modify/MenuLayer.hpp>
#include <Geode/utils/web.hpp>

#include <Windows.h>
#pragma comment(lib, "advapi32.lib")

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace {
    // Radius of the coloured disc inside GJ_profileButton_001.png, plus a sliver
    // that tucks under the black ring.
    constexpr float AVATAR_RADIUS = 21.5f;

    Ref<CCTexture2D> s_avatar;
    bool s_started = false;

    // The signed-in account's 64-bit Steam ID, or 0 if Steam isn't running.
    uint64_t getSteamID() {
        DWORD account = 0;
        DWORD size = sizeof(account);
        auto result = RegGetValueW(
            HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser",
            RRF_RT_REG_DWORD, nullptr, &account, &size
        );
        if (result != ERROR_SUCCESS || account == 0) return 0;
        return 76561197960265728ull + account;
    }

    std::filesystem::path getSteamFolder() {
        wchar_t path[1024] = {};
        DWORD size = sizeof(path);
        auto result = RegGetValueW(
            HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath",
            RRF_RT_REG_SZ, nullptr, path, &size
        );
        if (result != ERROR_SUCCESS) return {};
        return path;
    }

    // Decodes the image and cuts it into a circle with a smooth edge.
    CCTexture2D* makeRoundTexture(ByteVector const& bytes) {
        if (bytes.empty()) return nullptr;

        auto image = new CCImage();
        CCTexture2D* texture = nullptr;
        if (image->initWithImageData(const_cast<uint8_t*>(bytes.data()), bytes.size())
            && image->getBitsPerComponent() == 8) {
            int w = image->getWidth();
            int h = image->getHeight();
            int channels = image->hasAlpha() ? 4 : 3;
            auto source = image->getData();
            int side = std::min(w, h);

            std::vector<uint8_t> pixels(static_cast<size_t>(side) * side * 4);
            float middle = side / 2.f;
            for (int y = 0; y < side; y++) {
                for (int x = 0; x < side; x++) {
                    // Take the centre square if the picture isn't square.
                    auto from = source + ((y + (h - side) / 2) * w + x + (w - side) / 2) * channels;
                    auto to = pixels.data() + (y * side + x) * 4;
                    float distance = std::hypot(x + .5f - middle, y + .5f - middle);
                    float cover = std::clamp(middle - distance, 0.f, 1.f);
                    to[0] = from[0];
                    to[1] = from[1];
                    to[2] = from[2];
                    to[3] = static_cast<uint8_t>(cover * 255.f);
                }
            }

            texture = new CCTexture2D();
            if (texture->initWithData(
                pixels.data(), kCCTexture2DPixelFormat_RGBA8888, side, side,
                CCSize(static_cast<float>(side), static_cast<float>(side))
            )) {
                texture->setAntiAliasTexParameters();
                texture->autorelease();
            }
            else {
                texture->release();
                texture = nullptr;
            }
        }
        image->release();
        return texture;
    }

    void showAvatar(MenuLayer* menu) {
        if (!s_avatar || !menu->m_profileButton) return;
        auto icon = menu->m_profileButton->getNormalImage();
        if (!icon) return;

        if (auto old = icon->getChildByID("steam-avatar"_spr)) old->removeFromParent();

        auto sprite = CCSprite::createWithTexture(s_avatar);
        sprite->setID("steam-avatar"_spr);
        // Our pixels aren't premultiplied, so blend them the plain way.
        sprite->setBlendFunc({ GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA });
        sprite->setScale(AVATAR_RADIUS * 2.f / sprite->getContentSize().width);
        sprite->setPosition(icon->getContentSize() / 2.f);
        icon->addChild(sprite, 10);
    }

    // Pulls the full-size picture's address out of the profile XML.
    std::optional<std::string> findAvatarURL(std::string const& xml) {
        constexpr std::string_view START = "<avatarFull><![CDATA[";
        auto start = xml.find(START);
        if (start == std::string::npos) return std::nullopt;
        start += START.size();
        auto end = xml.find("]]>", start);
        if (end == std::string::npos) return std::nullopt;
        auto url = xml.substr(start, end - start);
        if (!url.starts_with("https://")) return std::nullopt;
        return url;
    }
}

class $modify(SteamAvatarMenuLayer, MenuLayer) {
    struct Fields {
        TaskHolder<web::WebResponse> m_profileTask;
        TaskHolder<web::WebResponse> m_imageTask;
    };

    bool init() {
        if (!MenuLayer::init()) return false;
        if (!Mod::get()->getSettingValue<bool>("steam-avatar")) return true;

        auto id = getSteamID();
        if (!id) return true;

        // Steam's own copy, once per launch, so there's something to show instantly.
        if (!s_started) {
            s_started = true;
            auto folder = getSteamFolder();
            if (!folder.empty()) {
                auto file = folder / "config" / "avatarcache" / fmt::format("{}.png", id);
                std::ifstream stream(file, std::ios::binary);
                ByteVector bytes { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
                s_avatar = makeRoundTexture(bytes);
            }
        }
        showAvatar(this);
        this->downloadAvatar(id);
        return true;
    }

    // The tasks belong to this menu, so leaving it cancels them safely.
    void downloadAvatar(uint64_t id) {
        m_fields->m_profileTask.spawn(
            web::WebRequest().get(fmt::format("https://steamcommunity.com/profiles/{}?xml=1", id)),
            [this](web::WebResponse res) {
                if (!res.ok()) return;
                auto url = findAvatarURL(res.string().unwrapOr(""));

                // Only download again if the picture changed since last time.
                static std::string s_shownURL;
                if (!url || *url == s_shownURL) return;

                m_fields->m_imageTask.spawn(
                    web::WebRequest().get(*url),
                    [this, url = *url](web::WebResponse res) {
                        if (!res.ok()) return;
                        if (auto texture = makeRoundTexture(res.data())) {
                            s_avatar = texture;
                            s_shownURL = url;
                            showAvatar(this);
                        }
                    }
                );
            }
        );
    }
};

#endif
