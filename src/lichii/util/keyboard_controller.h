// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <optional>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTextDocumentFragment>

#include "common/settings_enums.h"
#include "lichii/util/keyboard_input.h"

class QWidget;

namespace Lichii {
namespace UiFeedback {
enum class Cue;
}

class KeyboardOverlay;
class KeyboardPanel;

class KeyboardController final : public QObject {
public:
    KeyboardController(QObject* parent, std::function<Settings::Language()> system_language);

    bool HandleControllerKey(QWidget* window, Qt::Key key, bool repeated = false);
    bool IsOpenFor(const QWidget* window) const;
    void UseNonControllerInput(const QWidget* window);
    void Dismiss();

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool Open(QWidget* field, bool controller = false);
    void SwitchLayout(KeyboardLanguage language);
    void ApplyLayout();
    void SwitchInputMode(KeyboardMode mode);
    KeyboardMode& ChineseModeFor(KeyboardLanguage language);
    void SaveEditorText();
    void Cancel();
    bool Insert(const QString& text);
    bool TypeText(const QString& text);
    void UpdateComposition();
    void UpdateEditorState();
    void TrackCursorFeedback(UiFeedback::Cue cue);
    bool FlushComposition();
    void SendEditorKey(Qt::Key key);
    void Confirm(bool pointer = false);
    KeyboardPanel* Panel() const;
    KeyboardOverlay* OverlayFor(QWidget* window);

    QHash<QWidget*, QPointer<KeyboardOverlay>> overlays;
    QPointer<KeyboardOverlay> active;
    QPointer<QWidget> editor;
    std::function<Settings::Language()> system_language;
    KeyboardInput input;
    KeyboardLanguage selected_layout = KeyboardLanguage::EnglishUS;
    std::optional<KeyboardLanguage> last_system_layout;
    KeyboardMode simplified_mode = KeyboardMode::Default;
    KeyboardMode traditional_mode = KeyboardMode::Zhuyin;
    QMetaObject::Connection editor_state_connection;
    QMetaObject::Connection editor_selection_connection;
    QMetaObject::Connection editor_text_connection;
    QMetaObject::Connection editor_rejection_connection;
    QString initial_line;
    QTextDocumentFragment initial_document;
    int initial_cursor = 0;
    int initial_anchor = 0;
    bool literal = false;
    bool pointer_cancelled_picker = false;
    bool sending_input = false;
    bool input_rejected = false;
};

} // namespace Lichii
