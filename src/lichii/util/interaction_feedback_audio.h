// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <vector>
#include <SDL3/SDL_audio.h>
#include "lichii/util/interaction_feedback.h"

namespace Lichii::UiFeedback {

class Audio final {
public:
    Audio();
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

private:
    void OpenDevice();
    void PlayCue(Playback playback);

    std::array<std::vector<float>, static_cast<std::size_t>(Cue::Count)> samples;
    std::array<std::vector<float>, GameScrollPitchSteps.size()> scroll_samples;
    SDL_AudioStream* stream = nullptr;
    SDL_AudioStream* transition_stream = nullptr;
    SDL_AudioStream* arrival_stream = nullptr;
    SDL_AudioDeviceID device = 0;
    bool tried_open = false;
};

} // namespace Lichii::UiFeedback
