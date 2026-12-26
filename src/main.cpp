#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <array>
#include <cmath>
#include <set>
#include <vector>

using namespace geode::prelude;

// SOLVER-BASLA
// Derinlik oncelikli arama: her dilimde "basma / bas", olunce geri don
struct Solver {
    using Key = std::array<long long, 6>;
    std::vector<char> path;
    std::set<Key> seen;

    void clear() { path.clear(); seen.clear(); }

    // false: bu duruma daha once gelindi ve cikis bulunamadi
    bool decide(size_t k, Key const& key, bool& hold) {
        if (k >= path.size()) {
            if (!seen.insert(key).second) return false;
            path.resize(k + 1, 0);
        }
        hold = path[k];
        return true;
    }

    bool backtrack() {
        while (!path.empty()) {
            if (!path.back()) { path.back() = 1; return true; }
            path.pop_back();
        }
        return false;
    }
};
// SOLVER-BITIR

enum class Phase { Off, Search, Play };

static Phase s_phase = Phase::Off;
static bool s_showcase = false;
static bool s_injecting = false;
static bool s_dead = false;
static bool s_solved = false;
static bool s_held = false;
static unsigned int s_startTick = 0;
static int s_tries = 0;
static float s_best = 0.f;
static float s_oldSpeed = 1.f;
static Solver s_solver;

static constexpr std::array<char const*, 6> STATS = {"1", "2", "4", "6", "8", "12"};

static void setSpeed(float speed) {
    CCDirector::get()->getScheduler()->setTimeScale(speed);
}

static void press(GJBaseGameLayer* layer, bool down) {
    s_injecting = true;
    layer->handleButton(down, 1, true);
    s_injecting = false;
    s_held = down;
}

class $modify(ShowcasePlayLayer, PlayLayer) {
    struct Fields {
        bool oldTestMode = false;
        int attempts = 0, jumps = 0, clicks = 0;
        std::array<int, 6> progress{};
        std::array<int, 6> stats{};
        CCLabelBMFont* label = nullptr;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        s_phase = Phase::Off;
        s_showcase = false;
        return PlayLayer::init(level, dontCreateObjects);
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

    void startBot() {
        if (s_phase != Phase::Off) return;
        if (m_isPlatformer) {
            Notification::create("Bot platformer bolumlerde calismiyor")->show();
            return;
        }
        m_fields->oldTestMode = m_isTestMode;
        m_fields->attempts = m_level->m_attempts.value();
        m_fields->jumps = m_level->m_jumps.value();
        m_fields->clicks = m_level->m_clicks.value();
        m_fields->progress = this->readProgress();
        for (size_t i = 0; i < STATS.size(); i++)
            m_fields->stats[i] = GameStatsManager::get()->getStat(STATS[i]);

        if (m_isPracticeMode) this->togglePracticeMode(false);
        s_solver.clear();
        s_tries = 0;
        s_best = 0.f;
        s_solved = false;
        s_phase = Phase::Search;
        s_showcase = true;
        m_isTestMode = true;

        auto label = CCLabelBMFont::create("Bot cozuyor...", "bigFont.fnt");
        auto size = CCDirector::get()->getWinSize();
        label->setPosition({size.width / 2, size.height - 40.f});
        label->setScale(0.4f);
        this->addChild(label, 1000);
        m_fields->label = label;

        s_oldSpeed = CCDirector::get()->getScheduler()->getTimeScale();
        setSpeed(static_cast<float>(Mod::get()->getSettingValue<int64_t>("speed")));
        this->resetLevelFromStart();
    }

    void removeLabel() {
        if (m_fields->label) m_fields->label->removeFromParent();
        m_fields->label = nullptr;
    }

    void stopBot() {
        if (s_phase == Phase::Off) return;
        setSpeed(s_oldSpeed);
        s_phase = Phase::Play;
        s_solver.clear();
        this->resetLevelFromStart();
        this->restoreCounters();
        this->verifySave();
        this->removeLabel();
        s_phase = Phase::Off;
        s_showcase = false;
        m_isTestMode = m_fields->oldTestMode;
        this->resetLevelFromStart();
    }

    // Her kareden sonra: olduysek geri don, cozduysek bastan oynat
    void botStep() {
        if (s_phase != Phase::Search) return;
        s_best = std::max(s_best, this->getCurrentPercent());
        if (s_solved) {
            s_solved = false;
            s_phase = Phase::Play;
            setSpeed(s_oldSpeed);
            this->removeLabel();
            Notification::create("Yol bulundu! Showcase basliyor")->show();
            this->resetLevelFromStart();
        }
        else if (s_dead) {
            s_tries++;
            if (s_solver.backtrack()) this->resetLevelFromStart();
            else {
                Notification::create("Bot yol bulamadi. Hassasiyeti 4 yap.")->show();
                this->stopBot();
                return;
            }
        }
        if (m_fields->label) {
            auto text = fmt::format("Bot cozuyor: en iyi %{}  deneme {}", static_cast<int>(s_best), s_tries);
            m_fields->label->setString(text.c_str());
        }
    }

    void resetLevel() {
        PlayLayer::resetLevel();
        if (!s_showcase) return;
        m_isTestMode = true;
        s_dead = false;
        s_startTick = m_gameState.m_currentProgress;
        press(this, false);
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // m_anticheatSpike oyunun kendi kontrolu, ona dokunmuyoruz
        if (s_phase == Phase::Search && object != m_anticheatSpike) {
            if (!s_solved) s_dead = true;
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void levelComplete() {
        if (s_phase == Phase::Search) {
            if (!s_dead) s_solved = true;
            return;
        }
        if (s_showcase) m_isTestMode = true;
        PlayLayer::levelComplete();
    }

    void onQuit() {
        bool active = s_showcase;
        if (active) {
            setSpeed(s_oldSpeed);
            this->restoreCounters();
        }
        PlayLayer::onQuit();
        if (active) this->verifySave();
        s_phase = Phase::Off;
        s_showcase = false;
    }
};

class $modify(GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        bool inPlay = static_cast<GJBaseGameLayer*>(PlayLayer::get()) == this;
        // Bot oynarken dokunuslarin karismasin
        if (inPlay && s_phase != Phase::Off && !s_injecting) return;
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        bool inPlay = static_cast<GJBaseGameLayer*>(PlayLayer::get()) == this;
        if (inPlay && s_phase != Phase::Off && !s_dead && !s_solved && m_player1) {
            unsigned int step = Mod::get()->getSettingValue<int64_t>("precision");
            size_t k = (m_gameState.m_currentProgress - s_startTick) / step;
            bool hold = s_held;

            if (s_phase == Phase::Play) {
                hold = k < s_solver.path.size() && s_solver.path[k];
            }
            else if (k >= s_solver.path.size() || static_cast<bool>(s_solver.path[k]) != s_held) {
                auto p = m_player1;
                long long flags = p->m_isShip | p->m_isBird << 1 | p->m_isBall << 2
                    | p->m_isDart << 3 | p->m_isRobot << 4 | p->m_isSpider << 5
                    | p->m_isSwing << 6 | p->m_isUpsideDown << 7 | p->m_isOnGround << 8
                    | (p->m_vehicleSize < 1.f) << 9 | s_held << 10;
                long long second = m_player2 ? std::llround(m_player2->getPositionY() * 2) : 0;
                Solver::Key key = {
                    static_cast<long long>(k),
                    std::llround(p->getPositionY() * 2),
                    std::llround(p->m_yVelocity * 20),
                    flags, second,
                    std::llround(p->m_playerSpeed * 100)
                };
                if (!s_solver.decide(k, key, hold)) s_dead = true;
            }
            if (!s_dead && hold != s_held) press(this, hold);
        }
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void update(float dt) {
        GJBaseGameLayer::update(dt);
        auto play = PlayLayer::get();
        if (play && static_cast<GJBaseGameLayer*>(play) == this)
            static_cast<ShowcasePlayLayer*>(play)->botStep();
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
    void customSetup() {
        PauseLayer::customSetup();
        if (!PlayLayer::get()) return;

        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        auto sprite = ButtonSprite::create(s_phase == Phase::Off ? "Bot" : "Cikis");
        sprite->setScale(0.6f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(ShowcasePauseLayer::onBot)
        );
        button->setPosition({45.f, 22.f});
        menu->addChild(button);
        this->addChild(menu, 10);
    }

    void onBot(CCObject*) {
        auto play = static_cast<ShowcasePlayLayer*>(PlayLayer::get());
        if (!play) return;
        bool start = s_phase == Phase::Off;
        this->onResume(nullptr);
        if (start) play->startBot();
        else play->stopBot();
    }
};
