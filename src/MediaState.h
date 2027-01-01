#pragma once
#include "Media.h"
#include <array>
#include <optional>
#include <utility>

namespace fluidly::media {

using Tick = uint64_t;
enum class Player { Spotify, Spotifast, Other, None };
inline constexpr std::array players{Player::Spotify, Player::Spotifast, Player::Other};
template<class T> using Slots = std::array<T, players.size()>;
constexpr Slots<bool> allPlayers{true, true, true};
inline size_t index(Player player) { return static_cast<size_t>(player); }

struct Playback {
    Slots<uint64_t> sessions{}; // Nonzero only while that session is playing.
    Player preferred = Player::None;
    const wchar_t* otherExe = nullptr; // Static, known music player only.

    uint64_t session(Player player) const { return player == Player::None ? 0 : sessions[index(player)]; }
    Player choose(const Slots<bool>& eligible) const {
        if (session(preferred) && eligible[index(preferred)]) return preferred;
        for (auto player : players)
            if (session(player) && eligible[index(player)]) return player;
        return Player::None;
    }
};

// Use PCM presence, not packet arrival or which mirrored session Windows targets.
class Signal {
    static constexpr Tick settle = 100;
    Tick first = 0;
    std::optional<Tick> last;
public:
    static constexpr Tick gap = 180;
    void heard(Tick now) {
        if (!recent(now)) first = now;
        last = now;
    }
    bool recent(Tick now) const { return last && now - *last < gap; }
    bool steady(Tick now) const { return recent(now) && *last - first >= settle; }
};

struct Probe {
    bool missing = false;
    Signal signal;
};

class Selection {
    static constexpr Tick hold = 600;
    Player owner = Player::None;
    uint64_t session = 0;
    Tick holdUntil = 0;
public:
    Player choose(const Playback& playback, const Slots<Probe>& probes, Tick now) {
        Slots<bool> eligible{}, steady{};
        for (size_t i = 0; i < probes.size(); ++i) {
            eligible[i] = !probes[i].missing;
            steady[i] = eligible[i] && probes[i].signal.steady(now);
        }
        if (!playback.session(owner) || !eligible[index(owner)] || playback.session(owner) != session) {
            owner = playback.choose(steady);
            if (owner == Player::None) owner = playback.choose(eligible);
            session = playback.session(owner);
            holdUntil = now;
        }
        if (owner == Player::None) return owner;
        if (probes[index(owner)].signal.recent(now)) holdUntil = now + hold;
        else if (now >= holdUntil) {
            if (const auto audible = playback.choose(steady); audible != Player::None) {
                owner = audible;
                session = playback.session(owner);
                holdUntil = now + hold;
            }
        }
        return owner;
    }
};

struct Demand {
    bool metadata = false, visual = false, meters = false;
    bool capture() const { return visual || meters; }
    bool watch() const { return metadata || capture(); }
};

struct CaptureRequest {
    Demand demand;
    Playback playback;
    uint64_t epoch;
};

struct MetadataRequest {
    Player player = Player::None;
    uint64_t session = 0, epoch = 0;
    bool operator==(const MetadataRequest&) const = default;
};

// Serialized by the reader. Workers publish only against the subscriptions and
// playback they observed; a late completion cannot resurrect a cleared output.
class State {
    std::array<int, 3> subscribers{};
    uint64_t watchEpoch = 0, captureEpoch = 0;
    Playback playback;
    std::optional<Player> audioOwner;
    uint32_t audioPid = 0;
    MetadataRequest target;
    Snapshot latest;
    int32_t playbackError = 0, captureError = 0, metadataError = 0;

    void clearFrame(bool visual = true, bool meters = true) {
        if ((!visual || latest.bands.empty()) && (!meters || latest.levels == std::array<float, 3>{})) return;
        if (visual) latest.bands.clear();
        if (meters) latest.levels = {};
        ++latest.frame;
    }
    void setTrack(std::string title, std::string artist) {
        if (title == latest.title && artist == latest.artist) return;
        latest.title = std::move(title);
        latest.artist = std::move(artist);
        ++latest.track;
    }
    void refreshTarget(bool replacedProcess = false) {
        const auto player = !demand().metadata ? Player::None : audioOwner ? *audioOwner : playback.choose(allPlayers);
        const auto session = playback.session(player);
        if (target.player == player && target.session == session && !(session && replacedProcess)) return;
        target = {player, session, target.epoch + 1};
        metadataError = 0;
        setTrack({}, {});
    }
public:
    Demand demand() const { return {subscribers[0] > 0, subscribers[1] > 0, subscribers[2] > 0}; }
    uint64_t watch() const { return watchEpoch; }
    CaptureRequest capture() const { return {demand(), playback, captureEpoch}; }
    MetadataRequest metadata() const { return target; }

    void subscribe(Feed feed, bool visible) {
        const auto before = demand();
        subscribers[static_cast<size_t>(feed)] += visible ? 1 : -1;
        const auto after = demand();
        clearFrame(before.visual && !after.visual, before.meters && !after.meters);
        if (before.capture() && !after.capture()) {
            ++captureEpoch;
            audioOwner.reset();
            audioPid = 0;
            captureError = 0;
        }
        if (before.watch() && !after.watch()) {
            ++watchEpoch;
            playback = {};
            playbackError = 0;
            setTrack({}, {});
        }
        refreshTarget();
    }
    void setPlayback(uint64_t epoch, Playback next, int32_t error = 0) {
        if (epoch != watchEpoch || !demand().watch()) return;
        if (audioOwner && playback.sessions != next.sessions &&
            (!next.session(*audioOwner) || next.session(*audioOwner) != playback.session(*audioOwner))) {
            audioOwner.reset();
            audioPid = 0;
            captureError = 0;
            clearFrame();
        }
        playback = next;
        playbackError = error;
        refreshTarget();
    }
    void setFile(uint64_t epoch, const std::string& title, const std::string& artist) {
        if (epoch == watchEpoch && demand().metadata) setTrack(title, artist);
    }
    void setMetadata(MetadataRequest request, std::string title, std::string artist, int32_t error = 0) {
        if (!request.session || request != target) return;
        metadataError = error;
        setTrack(std::move(title), std::move(artist));
    }
    void setCapture(const CaptureRequest& request, Player owner, bool signal, bool received,
                    std::string& bands, const std::array<float, 3>& levels, int32_t error = 0, uint32_t pid = 0) {
        const auto now = demand();
        if (!now.capture() || request.epoch != captureEpoch || request.playback.sessions != playback.sessions) return;
        const bool replacedProcess = audioOwner == owner && audioPid && pid && pid != audioPid;
        if (audioOwner != owner || replacedProcess || !signal) clearFrame();
        audioOwner = owner;
        audioPid = pid;
        captureError = error;
        refreshTarget(replacedProcess);
        if (!signal || !received) return;
        const bool visual = now.visual && request.demand.visual;
        const bool meters = now.meters && request.demand.meters;
        if (visual) latest.bands.swap(bands);
        if (meters) latest.levels = levels;
        if (visual || meters) ++latest.frame;
    }
    bool read(Snapshot& cursor, bool visualizer) const {
        cursor.error = playbackError ? playbackError : captureError ? captureError : metadataError;
        const bool newFrame = cursor.frame != latest.frame;
        if (newFrame) {
            cursor.frame = latest.frame;
            cursor.levels = latest.levels;
            if (visualizer) cursor.bands = latest.bands;
        }
        if (visualizer) return newFrame;
        if (cursor.track == latest.track) return false;
        cursor.track = latest.track;
        cursor.title = latest.title;
        cursor.artist = latest.artist;
        return true;
    }
};

} // namespace fluidly::media
