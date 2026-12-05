// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <functional>
#include <optional>

class QWidget;
class QAbstractButton;

namespace Lichii::UiFeedback {

enum class Cue {
    Move, Confirm, Back, MenuOpen, Tab, Finish,
    ToggleOn, ToggleOff, RadioSelect, SliderTick, SliderRelease,
    GameFocus, GameScroll, AllGamesFocus, AllGamesOpen, SettingsOpen,
    ProfileFocus, ProfileOpen, ProfileShown, HomeReturn, SettingsCategoryFocus,
    Launch, Resume, FavoriteOn, FavoriteOff, Expand, Collapse,
    AccountFocus, AccountSelect, SelectionFocus, AvatarSelect, Binding, Reset,
    Screenshot, AmiiboError, AmiiboComplete, NetworkError, NetworkJoined,
    KeyFocus, DeleteFocus, FinishFocus, OptionFocus, Key, KeyDown, KeyUp, KeyRepeat,
    Delete, DeleteRepeat, Option, OptionRepeat, OptionsOpen, ShiftOnce, ShiftLock, ShiftOff,
    CandidateFocus, CandidatePage, CandidateCommit, CursorMove, CursorTouch, KeyboardShow, KeyboardHide,
    KeyboardFinish, KeyboardFinishDown, KeyboardFinishUp, KeyboardError, CursorError, ScrollError,
    LibraryGamesAdded,
    Count,
};

inline constexpr std::array GameScrollPitchSteps{-5, 0, -3, 2, -5, -3, 0, -3, -7, -5, -3, 0, 2};
inline constexpr auto PointerFeedbackManagedProperty = "lichiiPointerFeedbackManaged";
inline constexpr auto DeferredButtonDecisionProperty = "lichiiDeferredButtonDecision";

struct Playback {
    Cue cue;
    int semitones = 0;
};

void SetPlayer(std::function<void(Playback)> player);
void Play(Cue cue, int semitones = 0);
void PlayGameScroll(unsigned step);
void SetFocusCue(QWidget& widget, Cue cue);
Cue FocusCue(const QWidget& widget);
std::optional<Cue> ButtonDecisionCue(QAbstractButton& button);

class NavigationBoundary {
public:
    void Reset();
    bool Arrive();

private:
    bool blocked = false;
};

// A view can supply a more specific cue during dispatch. Generic feedback is a fallback.
class ActionScope final {
public:
    ActionScope();
    ~ActionScope();
    ActionScope(const ActionScope&) = delete;
    ActionScope& operator=(const ActionScope&) = delete;

    void Fallback(Cue cue);
    void FlushFallback();
    bool Played() const;

private:
    friend void Play(Cue cue, int semitones);
    ActionScope* parent;
    std::optional<Cue> fallback;
    bool played = false;
};

} // namespace Lichii::UiFeedback
