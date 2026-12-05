// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <utility>
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QDialogButtonBox>
#include <QWidget>
#include "lichii/util/interaction_feedback.h"

namespace Lichii::UiFeedback {
namespace {
std::function<void(Playback)> player;
ActionScope* current_action = nullptr;
constexpr auto FocusCueProperty = "lichiiInteractionFocusCue";
} // namespace

void SetPlayer(std::function<void(Playback)> next_player) {
    player = std::move(next_player);
}

void Play(Cue cue, int semitones) {
    if (current_action) {
        current_action->played = true;
    }
    if (player) {
        player({cue, semitones});
    }
}

void PlayGameScroll(unsigned step) {
    const auto index = step < GameScrollPitchSteps.size() ? step : 0;
    Play(Cue::GameScroll, GameScrollPitchSteps[index]);
}

void NavigationBoundary::Reset() {
    blocked = false;
}

bool NavigationBoundary::Arrive() {
    return !std::exchange(blocked, true);
}

void SetFocusCue(QWidget& widget, Cue cue) {
    widget.setProperty(FocusCueProperty, static_cast<int>(cue));
}

Cue FocusCue(const QWidget& widget) {
    bool valid = false;
    const int cue = widget.property(FocusCueProperty).toInt(&valid);
    if (valid && cue >= 0 && cue < static_cast<int>(Cue::Count)) {
        return static_cast<Cue>(cue);
    }
    if (qobject_cast<const QAbstractButton*>(&widget) ||
        qobject_cast<const QAbstractSlider*>(&widget)) {
        return Cue::SelectionFocus;
    }
    return Cue::Move;
}

std::optional<Cue> ButtonDecisionCue(QAbstractButton& button) {
    if (button.property(DeferredButtonDecisionProperty).toBool()) {
        return std::nullopt;
    }
    const auto* box = qobject_cast<const QDialogButtonBox*>(button.parentWidget());
    return button.property("controllerBackButton").toBool() ||
                   (box && box->buttonRole(&button) == QDialogButtonBox::RejectRole)
               ? Cue::Back
               : Cue::Confirm;
}

ActionScope::ActionScope() : parent(std::exchange(current_action, this)) {}

ActionScope::~ActionScope() {
    FlushFallback();
    current_action = parent;
    if (played && parent) {
        parent->played = true;
    }
}

void ActionScope::FlushFallback() {
    if (!played && fallback) {
        played = true;
        Play(*fallback);
    }
}

void ActionScope::Fallback(Cue cue) {
    if (!fallback) {
        fallback = cue;
    }
}

bool ActionScope::Played() const {
    return played;
}

} // namespace Lichii::UiFeedback
