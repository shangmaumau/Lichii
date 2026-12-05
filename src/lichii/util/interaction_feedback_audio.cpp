// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>
#include <QFile>
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_iostream.h>

#include "common/settings.h"
#include "lichii/util/interaction_feedback_audio.h"

namespace Lichii::UiFeedback {
namespace {

constexpr SDL_AudioSpec Format{SDL_AUDIO_F32, 1, 48000};
constexpr int MaxWaveBytes = 512 * 1024;
constexpr int TransitionMinBytes = Format.freq * sizeof(float) / 8;
constexpr int StepFadeMs = 8;

std::optional<Cue> StepGroup(Cue cue) {
    switch (cue) {
    case Cue::Move:
    case Cue::GameFocus:
    case Cue::AllGamesFocus:
    case Cue::SelectionFocus:
    case Cue::SettingsCategoryFocus:
        return Cue::Move;
    case Cue::KeyFocus:
    case Cue::OptionFocus:
    case Cue::DeleteFocus:
    case Cue::FinishFocus:
    case Cue::CandidateFocus:
    case Cue::CandidatePage:
        return Cue::KeyFocus;
    case Cue::Key:
    case Cue::KeyRepeat:
        return Cue::Key;
    case Cue::Delete:
    case Cue::DeleteRepeat:
        return Cue::Delete;
    case Cue::SliderTick:
    case Cue::Tab:
    case Cue::CursorMove:
        return cue;
    default:
        return std::nullopt;
    }
}

struct Asset {
    Cue cue;
    const char* path;
    int volume;
    std::optional<Cue> fallback = std::nullopt;
};

constexpr auto Assets = std::to_array<Asset>({
#include "interaction_sound_assets.inc"
});
static_assert([] {
    std::array<bool, static_cast<std::size_t>(Cue::Count)> present{};
    for (const auto& asset : Assets) {
        present[static_cast<std::size_t>(asset.cue)] = true;
    }
    return std::ranges::all_of(present, [](bool value) { return value; });
}());

std::vector<float> Synthesize(Cue cue) {
    const bool move = cue == Cue::Move;
    const bool back = cue == Cue::Back;
    const bool blocked = cue == Cue::CursorError;
    const int duration = blocked ? 37 : move ? 8 : back ? 21 : 19;
    const float first = blocked ? 390.0f : move ? 680.0f : back ? 1190.0f : 1020.0f;
    const float last = blocked ? 250.0f : move ? 680.0f : back ? 580.0f : 1660.0f;
    const float attack = move ? 0.0008f : 0.00035f;
    const float ratio = move ? 1100.0f / 680.0f : 2.12f;
    const float overtone = move ? 0.26f : 0.37f;
    std::vector<float> wave(Format.freq * duration / 1000);
    for (std::size_t i = 0; i < wave.size(); ++i) {
        const float time = static_cast<float>(i) / Format.freq;
        const float position = static_cast<float>(i) / (wave.size() - 1);
        const float remaining = 1.0f - position;
        const float envelope = std::min(time / attack, 1.0f) * remaining * remaining;
        const float phase =
            2.0f * std::numbers::pi_v<float> * time * std::lerp(first, last, position / 2.0f);
        wave[i] = 0.12f * envelope * (std::sin(phase) + overtone * std::sin(phase * ratio));
    }
    return wave;
}

std::vector<float> ConvertSamples(const SDL_AudioSpec& source, const void* data, int size) {
    Uint8* output = nullptr;
    int output_size = 0;
    if (!SDL_ConvertAudioSamples(&source, static_cast<const Uint8*>(data), size, &Format, &output,
                                 &output_size)) {
        return {};
    }
    const std::unique_ptr<Uint8, decltype(&SDL_free)> converted(output, SDL_free);
    if (!converted || output_size <= 0) {
        return {};
    }
    const auto* first = reinterpret_cast<const float*>(converted.get());
    return {first, first + output_size / sizeof(float)};
}

std::vector<float> LoadAsset(const Asset& asset) {
    QFile file(QStringLiteral(":/lichii/interaction-sounds/") + QString::fromLatin1(asset.path));
    if (!file.open(QIODevice::ReadOnly) || file.size() > MaxWaveBytes) {
        return {};
    }
    const auto bytes = file.readAll();
    SDL_AudioSpec input{};
    Uint8* wave = nullptr;
    Uint32 size = 0;
    auto* io = SDL_IOFromConstMem(bytes.constData(), bytes.size());
    if (!io || !SDL_LoadWAV_IO(io, true, &input, &wave, &size)) {
        return {};
    }
    const std::unique_ptr<Uint8, decltype(&SDL_free)> decoded(wave, SDL_free);
    if (size > MaxWaveBytes || input.freq < 8000 || input.freq > 192000 || input.channels > 2) {
        return {};
    }

    const float gain = std::clamp(asset.volume, 0, 127) / 127.0f;
    if (gain == 0.0f) {
        return {};
    }
    auto result = ConvertSamples(input, decoded.get(), static_cast<int>(size));
    for (auto& sample : result) {
        sample *= gain;
    }
    return std::ranges::any_of(result, [](float sample) { return sample != 0.0f; })
               ? std::move(result)
               : std::vector<float>{};
}

} // namespace

Audio::Audio() : step_audio(Format.freq * StepFadeMs / 1000) {
    for (const auto& asset : Assets) {
        auto& wave = samples[static_cast<std::size_t>(asset.cue)];
        auto part = LoadAsset(asset);
        if (wave.empty()) {
            wave = std::move(part);
        } else {
            wave.insert(wave.end(), part.begin(), part.end());
        }
    }
    for (const auto cue : {Cue::Move, Cue::Confirm, Cue::Back, Cue::CursorError}) {
        auto& wave = samples[static_cast<std::size_t>(cue)];
        if (wave.empty()) {
            wave = Synthesize(cue);
        }
    }
    for (const auto& asset : Assets) {
        auto& wave = samples[static_cast<std::size_t>(asset.cue)];
        if (wave.empty() && asset.fallback) {
            wave = samples[static_cast<std::size_t>(*asset.fallback)];
        }
    }
    const auto& scroll = samples[static_cast<std::size_t>(Cue::GameScroll)];
    if (!scroll.empty()) {
        for (std::size_t i = 0; i < scroll_samples.size(); ++i) {
            SDL_AudioSpec pitched = Format;
            pitched.freq = static_cast<int>(std::lround(Format.freq *
                                                       std::exp2(GameScrollPitchSteps[i] / 12.0)));
            scroll_samples[i] = ConvertSamples(pitched, scroll.data(),
                                               static_cast<int>(scroll.size() * sizeof(float)));
        }
    }
    SetPlayer([this](Playback playback) { PlayCue(playback); });
}

Audio::~Audio() {
    SetPlayer({});
    if (step_stream) {
        SDL_DestroyAudioStream(step_stream);
    }
    if (arrival_stream) {
        SDL_DestroyAudioStream(arrival_stream);
    }
    if (transition_stream) {
        SDL_DestroyAudioStream(transition_stream);
    }
    for (auto* stream : interaction_streams) {
        SDL_DestroyAudioStream(stream);
    }
    if (device) {
        SDL_CloseAudioDevice(device);
    }
}

void Audio::OpenDevice() {
    tried_open = true;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return;
    }
    device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &Format);
    if (device) {
        arrival_stream = BindStream();
        step_stream = BindStream();
        if (step_stream) {
            SDL_SetAudioStreamGetCallback(step_stream, FillStepStream, &step_audio);
        }
        transition_stream = BindStream();
    }
}

SDL_AudioStream* Audio::BindStream() {
    auto* stream = SDL_CreateAudioStream(&Format, nullptr);
    if (stream && !SDL_BindAudioStream(device, stream)) {
        SDL_DestroyAudioStream(stream);
        return nullptr;
    }
    return stream;
}

SDL_AudioStream* Audio::AvailableInteractionStream() {
    const auto idle = std::ranges::find_if(interaction_streams, [](auto* stream) {
        return SDL_GetAudioStreamQueued(stream) == 0;
    });
    if (idle != interaction_streams.end()) {
        return *idle;
    }
    auto* stream = BindStream();
    if (stream) {
        interaction_streams.push_back(stream);
    }
    return stream;
}

void SDLCALL Audio::FillStepStream(void* userdata, SDL_AudioStream* stream, int needed, int) {
    if (needed <= 0) {
        return;
    }
    auto& mixer = *static_cast<StepAudioMixer*>(userdata);
    std::array<float, 512> buffer;
    auto frames = static_cast<std::size_t>(needed) / sizeof(float);
    while (frames > 0) {
        const auto count = std::min(frames, buffer.size());
        const auto mixed = mixer.Mix(std::span{buffer}.first(count));
        if (mixed > 0 &&
            !SDL_PutAudioStreamData(stream, buffer.data(), static_cast<int>(mixed * sizeof(float)))) {
            return;
        }
        if (mixed < count) {
            SDL_FlushAudioStream(stream);
            return;
        }
        frames -= mixed;
    }
}

void Audio::PlayCue(Playback playback) {
    const float volume = Settings::Volume();
    if (volume <= 0.0f) {
        if (step_stream && SDL_LockAudioStream(step_stream)) {
            step_audio.Clear();
            SDL_ClearAudioStream(step_stream);
            SDL_UnlockAudioStream(step_stream);
        }
        for (auto* stream : interaction_streams) {
            SDL_ClearAudioStream(stream);
        }
        if (transition_stream) {
            SDL_ClearAudioStream(transition_stream);
        }
        if (arrival_stream) {
            SDL_ClearAudioStream(arrival_stream);
        }
        return;
    }
    const auto* wave = &samples[static_cast<std::size_t>(playback.cue)];
    if (playback.cue == Cue::GameScroll) {
        const auto pitch = std::ranges::find(GameScrollPitchSteps, playback.semitones);
        if (pitch != GameScrollPitchSteps.end() &&
            !scroll_samples[pitch - GameScrollPitchSteps.begin()].empty()) {
            wave = &scroll_samples[pitch - GameScrollPitchSteps.begin()];
        }
    }
    if (wave->empty()) {
        return;
    }
    if (!tried_open) {
        OpenDevice();
    }
    if (!device) {
        return;
    }
    const float gain = std::min(volume, 1.0f);
    if (playback.cue == Cue::HomeReturn && transition_stream) {
        SDL_ClearAudioStream(transition_stream);
    }
    if (const auto group = StepGroup(playback.cue);
        group && step_stream && SDL_LockAudioStream(step_stream)) {
        // SDL holds the same stream lock while FillStepStream reads the active voices.
        step_audio.Start(*group, *wave);
        SDL_SetAudioStreamGain(step_stream, gain);
        SDL_UnlockAudioStream(step_stream);
        return;
    }
    const auto bytes = static_cast<int>(wave->size() * sizeof(float));
    SDL_AudioStream* output = nullptr;
    if (playback.cue == Cue::ProfileOpen || playback.cue == Cue::HomeReturn) {
        output = arrival_stream;
    } else if (playback.cue != Cue::ProfileShown && bytes > TransitionMinBytes) {
        output = transition_stream;
    }
    if (!output) {
        output = AvailableInteractionStream();
        if (!output) {
            return;
        }
    } else {
        SDL_ClearAudioStream(output);
    }
    if (!SDL_SetAudioStreamGain(output, gain)) {
        return;
    }
    if (SDL_PutAudioStreamData(output, wave->data(), bytes)) {
        SDL_FlushAudioStream(output);
    }
}

} // namespace Lichii::UiFeedback
