#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <array>
#include "macro.hpp"

using namespace geode::prelude;

enum class Mode { Off, Manual, Record, Bot };

static Mode s_mode = Mode::Off;
static bool s_showcase = false;
static bool s_injecting = false;
static Macro s_macro;

static constexpr std::array<char const*, 6> STATS = {"1", "2", "4", "6", "8", "12"};

class $modify(ShowcasePlayLayer, PlayLayer) {
    struct Fields {
        bool oldTestMode = false;
        bool oldMusicSync = false;
        int attempts = 0, jumps = 0, clicks = 0;
        std::array<int, 6> progress{};
        std::array<int, 6> stats{};
    };

    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        s_mode = Mode::Off;
        s_showcase = false;
        return PlayLayer::init(level, useReplay, dontCreateObjects);
    }

    std::array<int, 6> readProgress() {
        return {
            static_cast<int>(m_level->m_normalPercent.value()),
            m_level->m_practicePercent,
            static_cast<int>(m_level->m_orbCompletion.value()),
            static_cast<int>(m_level->m_newNormalPercent2.value()),
            m_level->m_bestTime,
            m_level->m_bestPoints
        };
    }

    auto macroPath() {
        int id = m_level->m_levelID.value();
        auto name = id != 0 ? std::to_string(id)
            : "yerel_" + std::to_string(std::hash<std::string>{}(std::string(m_level->m_levelName)));
        return Mod::get()->getSaveDir() / (name + ".macro");
    }

    void startShowcase(Mode mode) {
        if (s_mode != Mode::Off) return;

        if (mode == Mode::Bot) {
            auto text = file::readString(this->macroPath());
            if (text) s_macro.load(text.unwrap());
            else s_macro.clear();
            if (s_macro.inputs.empty()) {
                Notification::create("Bu bolum icin kayit yok. Once Kaydet.")->show();
                return;
            }
        }
        else s_macro.clear();

        m_fields->oldTestMode = m_isTestMode;
        m_fields->oldMusicSync = m_practiceMusicSync;
        m_fields->attempts = m_level->m_attempts.value();
        m_fields->jumps = m_level->m_jumps.value();
        m_fields->clicks = m_level->m_clicks.value();
        m_fields->progress = this->readProgress();
        for (size_t i = 0; i < STATS.size(); i++)
            m_fields->stats[i] = GameStatsManager::get()->getStat(STATS[i]);

        if (m_isPracticeMode) this->togglePracticeMode(false);
        s_mode = mode;
        s_showcase = true;
        m_isTestMode = true;
        this->resetLevelFromStart();

        if (mode == Mode::Record) {
            // Pratik modunda da bolumun kendi sarkisi (Jukebox dahil) calsin
            m_practiceMusicSync = true;
            this->togglePracticeMode(true);
        }
    }

    void restoreCounters() {
        m_level->m_attempts = m_fields->attempts;
        m_level->m_jumps = m_fields->jumps;
        m_level->m_clicks = m_fields->clicks;
    }

    // Kayit testi: ilerleme ve istatistikler degisti mi?
    void verifySave() {
        auto now = this->readProgress();
        bool levelOk = now == m_fields->progress;
        bool statsOk = true;
        for (size_t i = 0; i < STATS.size(); i++)
            if (GameStatsManager::get()->getStat(STATS[i]) != m_fields->stats[i]) statsOk = false;

        if (!levelOk) {
            auto const& p = m_fields->progress;
            m_level->m_normalPercent = p[0];
            m_level->m_practicePercent = p[1];
            m_level->m_orbCompletion = p[2];
            m_level->m_newNormalPercent2 = p[3];
            m_level->m_bestTime = p[4];
            m_level->m_bestPoints = p[5];
        }

        std::string msg = levelOk && statsOk ? "Kayit testi GECTI"
            : !levelOk ? "Kayit testi KALDI: yuzde degisti (geri alindi)"
            : "Kayit testi KALDI: istatistik degisti";
        log::info("{}", msg);
        Notification::create(msg)->show();
    }

    void stopShowcase() {
        if (s_mode == Mode::Off) return;
        if (m_isPracticeMode) this->togglePracticeMode(false);
        s_mode = Mode::Manual;
        this->resetLevelFromStart();
        this->restoreCounters();
        this->verifySave();
        s_mode = Mode::Off;
        s_showcase = false;
        m_isTestMode = m_fields->oldTestMode;
        m_practiceMusicSync = m_fields->oldMusicSync;
        this->resetLevelFromStart();
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        if (!s_showcase) return;
        m_isTestMode = true;
        if (s_mode == Mode::Record) s_macro.rewind(m_gameState.m_currentProgress);
        if (s_mode == Mode::Bot) s_macro.next = 0;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // m_anticheatSpike oyunun kendi kontrolu, ona dokunmuyoruz
        if (s_mode == Mode::Manual && object != m_anticheatSpike &&
            Mod::get()->getSettingValue<bool>("noclip")) {
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void levelComplete() {
        if (s_showcase) m_isTestMode = true;
        if (s_mode == Mode::Record) {
            auto ok = file::writeString(this->macroPath(), s_macro.serialize());
            Notification::create(ok ? "Bot kaydi saklandi" : "Kayit yazilamadi")->show();
        }
        PlayLayer::levelComplete();
    }

    void onQuit() {
        bool active = s_showcase;
        if (active) this->restoreCounters();
        PlayLayer::onQuit();
        if (active) this->verifySave();
        s_mode = Mode::Off;
        s_showcase = false;
    }
};

class $modify(GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        bool inPlay = static_cast<GJBaseGameLayer*>(PlayLayer::get()) == this;
        // Bot oynarken dokunuslarin karismasin
        if (inPlay && s_mode == Mode::Bot && !s_injecting) return;
        if (inPlay && s_mode == Mode::Record)
            s_macro.record(m_gameState.m_currentProgress, button, down, isPlayer1);
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        if (s_mode == Mode::Bot && static_cast<GJBaseGameLayer*>(PlayLayer::get()) == this) {
            long long tick = m_gameState.m_currentProgress;
            tick -= Mod::get()->getSettingValue<int64_t>("bot-offset");
            Input in;
            while (s_macro.pop(tick, in)) {
                s_injecting = true;
                this->handleButton(in.down, in.button, in.p1);
                s_injecting = false;
            }
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }
};

// Yuzde / en iyi skor kaydini engelle
class $modify(GJGameLevel) {
    void savePercentage(int percent, bool isPracticeMode, int clicks, int attempts, bool isChkValid) {
        if (s_showcase) return;
        GJGameLevel::savePercentage(percent, isPracticeMode, clicks, attempts, isChkValid);
    }
};

// Genel istatistikleri (ziplama, deneme, yildiz vb.) engelle
class $modify(GameStatsManager) {
    void incrementStat(char const* key, int amount) {
        if (s_showcase) return;
        GameStatsManager::incrementStat(key, amount);
    }
};

class $modify(ShowcasePauseLayer, PauseLayer) {
    void addShowcaseButton(CCMenu* menu, char const* text, float y, int tag) {
        auto sprite = ButtonSprite::create(text);
        sprite->setScale(0.55f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(ShowcasePauseLayer::onShowcase)
        );
        button->setPosition({60.f, y});
        button->setTag(tag);
        menu->addChild(button);
    }

    void customSetup() {
        PauseLayer::customSetup();
        if (!PlayLayer::get()) return;

        float top = CCDirector::get()->getWinSize().height - 25.f;
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        if (s_mode == Mode::Off) {
            this->addShowcaseButton(menu, "Showcase", top, static_cast<int>(Mode::Manual));
            this->addShowcaseButton(menu, "Kaydet", top - 30.f, static_cast<int>(Mode::Record));
            this->addShowcaseButton(menu, "Bot", top - 60.f, static_cast<int>(Mode::Bot));
        }
        else this->addShowcaseButton(menu, "Cikis", top, static_cast<int>(Mode::Off));
        this->addChild(menu, 10);
    }

    void onShowcase(CCObject* sender) {
        auto play = static_cast<ShowcasePlayLayer*>(PlayLayer::get());
        if (!play) return;
        auto mode = static_cast<Mode>(static_cast<CCNode*>(sender)->getTag());
        this->onResume(nullptr);
        if (mode == Mode::Off) play->stopShowcase();
        else play->startShowcase(mode);
    }
};
