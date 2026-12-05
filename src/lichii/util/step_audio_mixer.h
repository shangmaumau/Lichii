// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

#include "lichii/util/interaction_feedback.h"

namespace Lichii::UiFeedback {

class StepAudioMixer {
public:
    explicit StepAudioMixer(std::size_t fade_frames) : fade_frames(fade_frames) {}

    void Start(Cue group, std::span<const float> wave) {
        for (auto& voice : voices) {
            if (voice.group == group && voice.fade == 0 && voice.started) {
                voice.fade = std::min(fade_frames, voice.remaining.size());
                voice.remaining = voice.remaining.first(voice.fade);
            }
        }
        voices.push_back({group, wave});
    }

    std::size_t Mix(std::span<float> buffer) {
        std::ranges::fill(buffer, 0.0f);
        std::size_t written = 0;
        for (auto& voice : voices) {
            const auto count = std::min(buffer.size(), voice.remaining.size());
            for (std::size_t i = 0; i < count; ++i) {
                const float gain = voice.fade > 0
                                       ? static_cast<float>(voice.remaining.size() - i - 1) /
                                             static_cast<float>(voice.fade)
                                       : 1.0f;
                buffer[i] += voice.remaining[i] * gain;
            }
            voice.remaining = voice.remaining.subspan(count);
            voice.started |= count > 0;
            written = std::max(written, count);
        }
        std::erase_if(voices, [](const auto& voice) { return voice.remaining.empty(); });
        return written;
    }

    void Clear() {
        voices.clear();
    }

private:
    struct Voice {
        Cue group;
        std::span<const float> remaining;
        std::size_t fade = 0;
        bool started = false;
    };

    std::vector<Voice> voices;
    std::size_t fade_frames;
};

} // namespace Lichii::UiFeedback
