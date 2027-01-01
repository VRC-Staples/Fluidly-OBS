#pragma once
#include <cstdlib>
#include "MediaState.h"

inline void mediaCases() {
    // CHECK in Contract.cpp returns a failure status from its enclosing function.
    const auto run = []() -> int {
        using namespace fluidly;
        using namespace fluidly::media;
        State state;
        Snapshot overlay, visual, secondVisual;
        const Playback spotify{{1, 0}, Player::Spotify};
        const Playback mirrored{{1, 2}, Player::Spotifast};
        const std::array<float, 3> levels{.3f, .4f, .5f};
        std::string bands = "spectrum";

        state.subscribe(Feed::Metadata, true);
        state.setPlayback(state.watch(), spotify);
        const auto first = state.metadata();
        CHECK(first.session == 1 && !state.capture().demand.capture());
        state.setMetadata(first, "First", "Artist");
        state.setCapture(state.capture(), Player::Spotify, true, true, bands, levels);
        CHECK(state.read(overlay, false) && overlay.title == "First" && overlay.artist == "Artist");
        CHECK(overlay.frame == 0 && !state.read(visual, true));

        state.subscribe(Feed::Visualizer, true);
        state.subscribe(Feed::Meters, true);
        const auto playing = state.capture();
        state.setCapture(playing, Player::Spotify, true, true, bands, levels);
        CHECK(state.read(visual, true) && visual.bands == "spectrum" && visual.levels == levels);
        CHECK(state.read(secondVisual, true) && secondVisual.bands == visual.bands);
        state.setMetadata(first, "Updated", "Artist");
        CHECK(state.read(overlay, false) && overlay.title == "Updated" && overlay.levels == levels);
        CHECK(!state.read(visual, true));
        state.setCapture(playing, Player::Spotify, false, false, bands, levels);
        CHECK(state.read(visual, true) && visual.bands.empty() && visual.levels[0] == 0);
        CHECK(!state.read(overlay, false) && overlay.title == "Updated");
        bands = "resumed spectrum";
        state.setCapture(playing, Player::Spotify, true, true, bands, levels);
        CHECK(state.read(visual, true) && visual.bands == "resumed spectrum");

        state.setPlayback(state.watch(), {});
        state.setMetadata(first, "Late", "Artist");
        bands = "late frame";
        state.setCapture(playing, Player::Spotify, true, true, bands, levels);
        CHECK(state.read(overlay, false) && overlay.title.empty() && overlay.artist.empty());
        CHECK(state.read(visual, true) && visual.bands.empty() && visual.levels[0] == 0);
        CHECK(!state.read(overlay, false) && !state.read(visual, true));

        state.setPlayback(state.watch(), mirrored);
        state.setCapture(state.capture(), Player::Spotify, true, false, bands, levels);
        const auto oldOwner = state.metadata();
        CHECK(oldOwner.player == Player::Spotify);
        state.setMetadata(oldOwner, "Desktop", "Artist");
        CHECK(state.read(overlay, false) && overlay.title == "Desktop");
        state.setCapture(state.capture(), Player::Spotifast, true, false, bands, levels, 0, 21);
        const auto newOwner = state.metadata();
        state.setMetadata(oldOwner, "Stale desktop", "Artist");
        CHECK(newOwner.player == Player::Spotifast && state.read(overlay, false) && overlay.title.empty());
        state.setMetadata(newOwner, "Fast", "Artist");
        CHECK(state.read(overlay, false) && overlay.title == "Fast");
        state.setCapture(state.capture(), Player::Spotifast, false, false, bands, levels, 0, 22);
        state.setMetadata(newOwner, "Stale process", "Artist");
        CHECK(state.read(overlay, false) && overlay.title.empty());
        const auto replacement = state.metadata();
        state.setMetadata(replacement, "Replacement", "Artist");
        CHECK(state.read(overlay, false) && overlay.title == "Replacement");
        state.subscribe(Feed::Metadata, false);
        CHECK(state.read(overlay, false) && overlay.title.empty());
        state.subscribe(Feed::Metadata, true);
        state.setMetadata(replacement, "From before hide", "Artist");
        CHECK(!state.read(overlay, false));
        const auto visible = state.metadata();
        state.setMetadata(visible, "Visible", "Artist");
        CHECK(state.read(overlay, false) && overlay.title == "Visible");
        state.setCapture(state.capture(), Player::None, false, false, bands, levels, -1);
        state.setMetadata(visible, "Disconnected", "Artist");
        CHECK(state.read(overlay, false) && overlay.title.empty() && overlay.error == -1);

        state.subscribe(Feed::Metadata, false);
        state.subscribe(Feed::Visualizer, false);
        CHECK(state.capture().demand.capture() && !state.metadata().session);
        state.setCapture(state.capture(), Player::Spotify, true, true, bands, levels);
        CHECK(state.read(visual, true) && visual.bands.empty() && visual.levels == levels);
        const auto beforeHide = state.capture();
        const auto beforeWatch = state.watch();
        state.subscribe(Feed::Meters, false);
        CHECK(!state.capture().demand.capture() && !state.demand().watch());
        CHECK(state.read(visual, true) && visual.levels[0] == 0);
        state.subscribe(Feed::Visualizer, true);
        state.setPlayback(beforeWatch, mirrored);
        state.setCapture(beforeHide, Player::Spotify, true, true, bands, levels);
        CHECK(!state.metadata().session && !state.read(visual, true));

        // A Windows target change is not evidence that the audio moved.
        std::array<Probe, 2> probes{};
        Selection selected;
        CHECK(selected.choose(mirrored, probes, 0) == Player::Spotifast);
        probes[0].signal.heard(10);
        probes[0].signal.heard(120);
        CHECK(selected.choose(mirrored, probes, 120) == Player::Spotify);
        probes[1].signal.heard(140);
        probes[0].signal.heard(250);
        probes[1].signal.heard(250);
        CHECK(selected.choose(mirrored, probes, 250) == Player::Spotify);
        CHECK(selected.choose(mirrored, probes, 2000) == Player::Spotify);
        CHECK(selected.choose(mirrored, probes, 5000) == Player::Spotify);
        probes[1].signal.heard(5100);
        CHECK(selected.choose(mirrored, probes, 5100) == Player::Spotify);
        probes[1].signal.heard(5220);
        CHECK(selected.choose(mirrored, probes, 5220) == Player::Spotifast);
        CHECK(selected.choose(spotify, probes, 5221) == Player::Spotify);

        // PID lookup failure, or an activation still pending with no PCM, must
        // not stall a healthy candidate. A missing pair has no owner.
        Selection unavailable;
        probes = {};
        probes[1].missing = true;
        CHECK(unavailable.choose(mirrored, probes, 0) == Player::Spotify);
        probes[0].missing = true;
        CHECK(unavailable.choose(mirrored, probes, 100) == Player::None);
        probes[1].missing = false;
        CHECK(unavailable.choose(mirrored, probes, 200) == Player::Spotifast);
        probes[0].missing = false;
        probes[0].signal.heard(210);
        probes[0].signal.heard(330);
        CHECK(unavailable.choose(mirrored, probes, 330) == Player::Spotify);
        return 0;
    };
    if (const auto status = run()) std::exit(status);
}
