// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/util/keyboard_controller.h"
#include "lichii/util/interaction_feedback.h"

#include <utility>
#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QDoubleValidator>
#include <QInputMethodEvent>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QScopedValueRollback>
#include <QSpinBox>
#include <QTextEdit>
#include <QTimer>

#include "lichii/util/keyboard_overlay.h"
#include "lichii/util/keyboard_panel.h"

namespace Lichii {
using UiFeedback::Cue;
using UiFeedback::Play;
namespace {

QWidget* EditableField(QWidget* widget) {
    for (; widget; widget = widget->parentWidget()) {
        if (auto* line = qobject_cast<QLineEdit*>(widget)) {
            return line->isReadOnly() ? nullptr : line;
        }
        if (auto* text = qobject_cast<QTextEdit*>(widget)) {
            return text->isReadOnly() ? nullptr : text;
        }
        if (auto* text = qobject_cast<QPlainTextEdit*>(widget)) {
            return text->isReadOnly() ? nullptr : text;
        }
        if (qobject_cast<QAbstractButton*>(widget) || qobject_cast<KeyboardPanel*>(widget) ||
            widget->isWindow()) {
            return nullptr;
        }
    }
    return nullptr;
}

QWidget* FocusedEditor(QWidget* widget) {
    if (auto* spin = qobject_cast<QAbstractSpinBox*>(widget); spin && !spin->isReadOnly()) {
        return EditableField(spin->findChild<QLineEdit*>(QString{}, Qt::FindDirectChildrenOnly));
    }
    return EditableField(widget);
}

QTextCursor DocumentCursor(QWidget* editor) {
    if (const auto* text = qobject_cast<const QTextEdit*>(editor)) {
        return text->textCursor();
    }
    if (const auto* text = qobject_cast<const QPlainTextEdit*>(editor)) {
        return text->textCursor();
    }
    return {};
}

int CursorPosition(QWidget* editor) {
    if (const auto* line = qobject_cast<const QLineEdit*>(editor)) {
        return line->cursorPosition();
    }
    return DocumentCursor(editor).position();
}

bool CanOpen(const QWidget* field) {
    return field && field->isVisible() && field->isEnabled() &&
           field->window()->windowType() != Qt::Popup &&
           field->window()->objectName() != QStringLiteral("QtSoftwareKeyboardDialog") &&
           !field->window()->property("lichiiControllerInputCapture").toBool();
}

struct InputOptions {
    bool numeric = false;
    bool decimal = false;
    bool negative = false;
    bool sensitive = false;
    QString separator = QStringLiteral(".");
};

InputOptions OptionsFor(const QWidget& field) {
    const auto hints = field.inputMethodHints();
    InputOptions options;
    options.decimal = hints.testFlag(Qt::ImhFormattedNumbersOnly);
    options.numeric = options.decimal || hints.testFlag(Qt::ImhDigitsOnly);
    options.negative = options.decimal;
    options.sensitive = hints.testFlag(Qt::ImhSensitiveData) || hints.testFlag(Qt::ImhHiddenText);
    options.separator = field.locale().decimalPoint();
    if (const auto* line = qobject_cast<const QLineEdit*>(&field)) {
        options.sensitive |= line->echoMode() != QLineEdit::Normal;
        if (const auto* spin = qobject_cast<QSpinBox*>(line->parentWidget())) {
            options.numeric = true;
            options.decimal = false;
            options.negative = spin->minimum() < 0;
        } else if (const auto* double_spin = qobject_cast<QDoubleSpinBox*>(line->parentWidget())) {
            options.numeric = true;
            options.decimal = double_spin->decimals() > 0;
            options.negative = double_spin->minimum() < 0;
            options.separator = double_spin->locale().decimalPoint();
        } else if (const auto* validator = qobject_cast<const QIntValidator*>(line->validator())) {
            options.numeric = true;
            options.decimal = false;
            options.negative = validator->bottom() < 0;
        } else if (const auto* double_validator =
                       qobject_cast<const QDoubleValidator*>(line->validator())) {
            options.numeric = true;
            options.decimal = double_validator->decimals() != 0;
            options.negative = double_validator->bottom() < 0;
            options.separator = double_validator->locale().decimalPoint();
        }
    }
    return options;
}

KeyboardLanguage KeyboardLanguageFor(Settings::Language language) {
    switch (language) {
    case Settings::Language::Chinese:
    case Settings::Language::ChineseSimplified:
        return KeyboardLanguage::ChineseSimplified;
    case Settings::Language::Taiwanese:
    case Settings::Language::ChineseTraditional:
        return KeyboardLanguage::ChineseTraditional;
    case Settings::Language::EnglishBritish:
        return KeyboardLanguage::EnglishUK;
    default:
        return KeyboardLanguage::EnglishUS;
    }
}

bool SupportsInputModeSwitch(KeyboardLanguage language) {
    return language == KeyboardLanguage::ChineseSimplified ||
           language == KeyboardLanguage::ChineseTraditional;
}

} // namespace

KeyboardController::KeyboardController(QObject* parent,
                                       std::function<Settings::Language()> system_language_)
    : QObject(parent), system_language(std::move(system_language_)) {
    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* next) {
        if (!editor || !next || sending_input || QApplication::activePopupWidget()) {
            return;
        }
        auto* field = FocusedEditor(next);
        if (field == editor) {
            return;
        }
        if (!CanOpen(field) || field->window() != editor->window()) {
            FlushComposition();
            Dismiss();
        } else {
            Open(field);
        }
    });
}

bool KeyboardController::IsOpenFor(const QWidget* window) const {
    return editor && active && active->IsOpen() && editor->window() == window;
}

void KeyboardController::UseNonControllerInput(const QWidget* window) {
    if (auto* panel = Panel(); panel && (IsOpenFor(window) || window == panel)) {
        panel->SetControllerMode(false);
    }
}

KeyboardPanel* KeyboardController::Panel() const {
    return active ? static_cast<KeyboardPanel*>(active->Panel()) : nullptr;
}

KeyboardOverlay* KeyboardController::OverlayFor(QWidget* window) {
    if (auto* overlay = overlays.value(window).data()) {
        return overlay;
    }
    auto* panel = new KeyboardPanel(window);
    auto* overlay = new KeyboardOverlay(window, panel);
    overlays.insert(window, overlay);
    connect(window, &QObject::destroyed, this, [this, window] { overlays.remove(window); });
    const auto play_character = [panel] {
        Play(panel->IsRepeating() ? Cue::KeyRepeat
             : panel->IsControllerMode() ? Cue::Key : Cue::KeyUp);
    };
    const auto play_space = [panel] {
        Play(panel->IsRepeating() ? Cue::OptionRepeat : Cue::Option);
    };
    connect(panel, &KeyboardPanel::TextTyped, this, [this, play_character](const QString& text) {
        if (TypeText(text)) {
            play_character();
        }
    });
    connect(panel, &KeyboardPanel::SymbolTyped, this,
            [this, play_character, play_space](const QString& text) {
                if (FlushComposition() && Insert(text)) {
                    if (text == QStringLiteral(" ")) {
                        play_space();
                    } else {
                        play_character();
                    }
                }
            });
    connect(panel, &KeyboardPanel::SpacePressed, this, [this, play_space] {
        const bool chooses_candidate = !literal && !input.Candidates().isEmpty();
        if (TypeText(QStringLiteral(" "))) {
            if (chooses_candidate) {
                Play(Cue::CandidateCommit);
            } else {
                play_space();
            }
        }
    });
    connect(panel, &KeyboardPanel::ReturnPressed, this, [this] {
        if (FlushComposition() && Insert(QStringLiteral("\n"))) {
            Play(Cue::Option);
        }
    });
    connect(panel, &KeyboardPanel::CharacterPageChanged, this,
            &KeyboardController::FlushComposition);
    connect(panel, &KeyboardPanel::DeletePressed, this, [this, panel] {
        if (literal || !input.Backspace()) {
            SendEditorKey(Qt::Key_Backspace);
        }
        UpdateComposition();
        Play(panel->IsRepeating() ? Cue::DeleteRepeat : Cue::Delete);
    });
    connect(panel, &KeyboardPanel::Confirmed, this, &KeyboardController::Confirm);
    connect(panel, &KeyboardPanel::Dismissed, this, [this] {
        if (FlushComposition()) {
            Dismiss();
            Play(Cue::KeyboardHide);
        }
    });
    connect(panel, &KeyboardPanel::Cancelled, this, &KeyboardController::Cancel);
    connect(panel, &KeyboardPanel::CursorMoveRequested, this, [this, panel](Qt::Key key) {
        const auto target = editor;
        if (!target || !FlushComposition() || target != editor) {
            return;
        }
        const int previous = CursorPosition(target);
        const auto anchor = target->inputMethodQuery(Qt::ImAnchorPosition);
        SendEditorKey(key);
        if (target && target == editor) {
            panel->ReportCursorMove(CursorPosition(target) != previous ||
                                    target->inputMethodQuery(Qt::ImAnchorPosition) != anchor);
        }
    });
    connect(panel, &KeyboardPanel::InputModeRequested, this, &KeyboardController::SwitchInputMode);
    connect(panel, &KeyboardPanel::LayoutRequested, this, &KeyboardController::SwitchLayout);
    connect(panel, &KeyboardPanel::CandidateChosen, this, [this](int index) {
        const auto previous = input;
        if (Insert(input.AcceptCandidate(index))) {
            Play(Cue::CandidateCommit);
        } else {
            input = previous;
        }
        UpdateComposition();
    });
    return overlay;
}

bool KeyboardController::Open(QWidget* field, bool controller) {
    if (!CanOpen(field)) {
        return false;
    }
    const QPointer<QWidget> target(field);
    if (editor == field && IsOpenFor(field->window())) {
        return true;
    }
    if (editor) {
        FlushComposition();
    }
    if (!CanOpen(target)) {
        return false;
    }
    auto* window = target->window();
    if (active && active != overlays.value(window)) {
        Dismiss();
    }
    if (!CanOpen(target)) {
        return false;
    }
    active = OverlayFor(window);
    editor = field;
    SaveEditorText();
    QObject::disconnect(editor_state_connection);
    QObject::disconnect(editor_selection_connection);
    QObject::disconnect(editor_text_connection);
    QObject::disconnect(editor_rejection_connection);
    const auto options = OptionsFor(*field);
    literal = options.numeric || options.sensitive ||
              field->inputMethodHints().testFlag(Qt::ImhNoPredictiveText);
    input.Reset();
    const auto system_layout = KeyboardLanguageFor(system_language());
    if (last_system_layout != system_layout) {
        last_system_layout = system_layout;
        selected_layout = system_layout;
    }
    auto* panel = Panel();
    panel->SetSensitive(options.sensitive);
    panel->SetNumeric(options.numeric, options.decimal, options.negative, options.separator);
    panel->SetMultiline(qobject_cast<QTextEdit*>(field) || qobject_cast<QPlainTextEdit*>(field));
    ApplyLayout();
    if (auto* line = qobject_cast<QLineEdit*>(field)) {
        editor_state_connection = connect(line, &QLineEdit::cursorPositionChanged, this,
                                          &KeyboardController::UpdateEditorState);
        editor_selection_connection = connect(line, &QLineEdit::selectionChanged, this,
                                              &KeyboardController::UpdateEditorState);
        editor_text_connection =
            connect(line, &QLineEdit::textChanged, this, &KeyboardController::UpdateEditorState);
        editor_rejection_connection =
            connect(line, &QLineEdit::inputRejected, this, [this] {
                input_rejected = true;
                Play(Cue::KeyboardError);
            });
    } else if (auto* text = qobject_cast<QTextEdit*>(field)) {
        editor_state_connection = connect(text, &QTextEdit::cursorPositionChanged, this,
                                          &KeyboardController::UpdateEditorState);
        editor_selection_connection = connect(text, &QTextEdit::selectionChanged, this,
                                              &KeyboardController::UpdateEditorState);
    } else if (auto* plain_text = qobject_cast<QPlainTextEdit*>(field)) {
        editor_state_connection = connect(plain_text, &QPlainTextEdit::cursorPositionChanged, this,
                                          &KeyboardController::UpdateEditorState);
        editor_selection_connection = connect(plain_text, &QPlainTextEdit::selectionChanged, this,
                                              &KeyboardController::UpdateEditorState);
    }
    panel->BeginSession(controller);
    active->Open(field);
    Play(Cue::KeyboardShow);
    return true;
}

void KeyboardController::SwitchLayout(KeyboardLanguage language) {
    if (editor && !OptionsFor(*editor).sensitive && FlushComposition() && editor) {
        const bool changed = selected_layout != language;
        selected_layout = language;
        ApplyLayout();
        if (changed) {
            Play(Cue::RadioSelect);
        }
    }
}

void KeyboardController::ApplyLayout() {
    const auto language =
        OptionsFor(*editor).sensitive ? KeyboardLanguage::EnglishUS : selected_layout;
    const auto mode = literal                             ? KeyboardMode::DirectLatin
                      : SupportsInputModeSwitch(language) ? ChineseModeFor(language)
                                                          : KeyboardMode::Default;
    input.SetLanguage(language);
    input.SetMode(mode);
    Panel()->SetInputMode(language, mode, !literal && SupportsInputModeSwitch(language));
    UpdateComposition();
}

void KeyboardController::SwitchInputMode(KeyboardMode mode) {
    const auto language = input.Language();
    if (!editor || literal || !SupportsInputModeSwitch(language) ||
        mode == ChineseModeFor(language) || !FlushComposition() || !editor) {
        return;
    }
    ChineseModeFor(language) = mode;
    ApplyLayout();
}

KeyboardMode& KeyboardController::ChineseModeFor(KeyboardLanguage language) {
    return language == KeyboardLanguage::ChineseTraditional ? traditional_mode : simplified_mode;
}

void KeyboardController::SaveEditorText() {
    initial_line.clear();
    initial_document = {};
    if (const auto* line = qobject_cast<const QLineEdit*>(editor.data())) {
        initial_line = line->text();
        initial_cursor = line->cursorPosition();
        initial_anchor = initial_cursor == line->selectionStart() ? line->selectionEnd()
                                                                  : line->selectionStart();
        return;
    }
    const auto cursor = DocumentCursor(editor);
    initial_document = QTextDocumentFragment(cursor.document());
    initial_cursor = cursor.position();
    initial_anchor = cursor.anchor();
}

void KeyboardController::Cancel() {
    const QPointer<QWidget> target = editor;
    const auto line_text = initial_line;
    const auto document = initial_document;
    const int position = initial_cursor;
    const int anchor = initial_anchor;
    Dismiss();
    Play(Cue::Back);
    if (auto* line = qobject_cast<QLineEdit*>(target.data())) {
        if (line->text() != line_text) {
            line->setText(line_text);
        }
        if (target) {
            if (anchor >= 0 && anchor != position) {
                line->setSelection(anchor, position - anchor);
            } else {
                line->setCursorPosition(position);
            }
        }
    } else if (target) {
        auto cursor = DocumentCursor(target);
        if (QTextDocumentFragment(cursor.document()).toHtml() != document.toHtml()) {
            cursor.select(QTextCursor::Document);
            cursor.insertFragment(document);
        }
        if (!target) {
            return;
        }
        cursor.setPosition(anchor);
        cursor.setPosition(position, QTextCursor::KeepAnchor);
        if (auto* text = qobject_cast<QTextEdit*>(target.data())) {
            text->setTextCursor(cursor);
        } else if (auto* plain_text = qobject_cast<QPlainTextEdit*>(target.data())) {
            plain_text->setTextCursor(cursor);
        }
    }
}

void KeyboardController::Dismiss() {
    QObject::disconnect(editor_state_connection);
    QObject::disconnect(editor_selection_connection);
    QObject::disconnect(editor_text_connection);
    QObject::disconnect(editor_rejection_connection);
    editor.clear();
    initial_line.clear();
    initial_document = {};
    input.Reset();
    if (active) {
        active->Close();
        active.clear();
    }
}

bool KeyboardController::Insert(const QString& text) {
    if (text.isEmpty()) {
        return true;
    }
    if (!editor) {
        return false;
    }
    if (const auto* line = qobject_cast<QLineEdit*>(editor.data())) {
        const auto retained = line->text().size() - line->selectedText().size();
        if (retained + text.size() > line->maxLength()) {
            Play(Cue::KeyboardError);
            return false;
        }
    }
    const QScopedValueRollback guard(sending_input, true);
    const QScopedValueRollback rejection(input_rejected, false);
    QInputMethodEvent event;
    event.setCommitString(text);
    QApplication::sendEvent(editor, &event);
    return !input_rejected;
}

bool KeyboardController::TypeText(const QString& text) {
    if (literal) {
        return Insert(text);
    }
    const auto previous = input;
    const bool accepted = Insert(input.Feed(text));
    if (!accepted) {
        input = previous;
    }
    UpdateComposition();
    return accepted;
}

void KeyboardController::UpdateComposition() {
    if (auto* panel = Panel()) {
        panel->SetComposition(input.Preedit(), input.Candidates());
    }
    UpdateEditorState();
}

void KeyboardController::UpdateEditorState() {
    auto* panel = Panel();
    if (!panel || !editor) {
        return;
    }
    bool can_delete = !literal && !input.Preedit().isEmpty();
    bool can_confirm = true;
    qsizetype length = 0;
    qsizetype maximum = 0;
    if (const auto* line = qobject_cast<QLineEdit*>(editor.data())) {
        can_delete |= line->cursorPosition() > 0 || line->hasSelectedText();
        can_confirm = !input.Preedit().isEmpty() || line->hasAcceptableInput();
        if (line->echoMode() == QLineEdit::Normal && line->maxLength() < 32767) {
            length = line->text().size();
            maximum = line->maxLength();
        }
    } else if (const auto* text = qobject_cast<QTextEdit*>(editor.data())) {
        can_delete |= text->textCursor().position() > 0 || text->textCursor().hasSelection();
    } else if (const auto* plain_text = qobject_cast<QPlainTextEdit*>(editor.data())) {
        can_delete |= plain_text->textCursor().position() > 0 ||
                      plain_text->textCursor().hasSelection();
    }
    panel->SetEditorState(can_delete, can_confirm);
    panel->SetLength(length, maximum);
}

void KeyboardController::TrackCursorFeedback(Cue cue) {
    const auto target = editor;
    if (!target) {
        return;
    }
    const int previous = CursorPosition(target);
    QTimer::singleShot(0, this, [this, target, previous, cue] {
        if (target && target == editor && CursorPosition(target) != previous) {
            Play(cue);
        }
    });
}

bool KeyboardController::FlushComposition() {
    if (literal) {
        return true;
    }
    const auto previous = input;
    const bool inserted = Insert(input.Flush());
    if (!inserted) {
        input = previous;
    }
    UpdateComposition();
    return inserted;
}

void KeyboardController::SendEditorKey(Qt::Key key) {
    if (!editor) {
        return;
    }
    const QScopedValueRollback guard(sending_input, true);
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(editor, &press);
    if (editor) {
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
        QApplication::sendEvent(editor, &release);
    }
}

void KeyboardController::Confirm(bool pointer) {
    const bool composing = !literal && !input.Preedit().isEmpty();
    if (!FlushComposition()) {
        return;
    }
    if (composing) {
        Play(Cue::CandidateCommit);
        return;
    }
    if (auto* line = qobject_cast<QLineEdit*>(editor.data())) {
        if (!line->hasAcceptableInput()) {
            Play(Cue::KeyboardError);
            return;
        }
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(line->parentWidget())) {
            spin->interpretText();
        }
    }
    Dismiss();
    Play(pointer ? Cue::KeyboardFinishUp : Cue::KeyboardFinish);
}

bool KeyboardController::HandleControllerKey(QWidget* window, Qt::Key key, bool repeated) {
    if (IsOpenFor(window)) {
        Panel()->HandleControllerKey(key, repeated);
        return true;
    }
    auto* focus = QApplication::focusWidget();
    if (key != Qt::Key_Enter || !focus || focus->window() != window) {
        return false;
    }
    return Open(FocusedEditor(focus), true);
}

bool KeyboardController::eventFilter(QObject* watched, QEvent* event) {
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || sending_input) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            pointer_cancelled_picker = false;
        }
        if (auto* panel = Panel(); panel && !QApplication::activePopupWidget() &&
                                   panel->CancelLanguagePickerAt(mouse->globalPosition().toPoint())) {
            pointer_cancelled_picker = mouse->button() == Qt::LeftButton;
            return true;
        }
        if (editor && EditableField(widget) == editor) {
            FlushComposition();
        }
        break;
    }
    case QEvent::MouseButtonRelease: {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) {
            break;
        }
        if (pointer_cancelled_picker) {
            pointer_cancelled_picker = false;
            return true;
        }
        if (auto* field = EditableField(widget); CanOpen(field)) {
            const QPointer<QWidget> candidate(field);
            QTimer::singleShot(0, this, [this, candidate] {
                if (candidate && FocusedEditor(QApplication::focusWidget()) == candidate) {
                    Open(candidate);
                }
            });
        } else if (auto* panel = Panel(); panel && widget != panel && !panel->isAncestorOf(widget) &&
                   !QApplication::activePopupWidget()) {
            FlushComposition();
            Dismiss();
        }
        break;
    }
    case QEvent::KeyPress: {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_F2 && key->modifiers() == Qt::NoModifier &&
            Open(FocusedEditor(widget))) {
            return true;
        }
        if (!editor || FocusedEditor(widget) != editor) {
            break;
        }
        if (key->key() == Qt::Key_Escape) {
            if (Panel()->CloseLanguagePicker()) {
                Play(Cue::Back);
            } else {
                Cancel();
            }
            return true;
        }
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            (key->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
            Confirm();
            return true;
        }
        if (key->key() == Qt::Key_Backspace && !literal && input.Backspace()) {
            UpdateComposition();
            Play(key->isAutoRepeat() ? Cue::DeleteRepeat : Cue::Delete);
            return true;
        }
        FlushComposition();
        if (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right ||
            key->key() == Qt::Key_Home || key->key() == Qt::Key_End ||
            key->key() == Qt::Key_Up || key->key() == Qt::Key_Down) {
            TrackCursorFeedback(Cue::CursorMove);
        }
        break;
    }
    case QEvent::InputMethod:
        if (editor == widget) {
            FlushComposition();
        }
        break;
    case QEvent::Hide:
    case QEvent::Close:
        if (editor == widget || (editor && editor->window() == widget)) {
            Dismiss();
        }
        break;
    default:
        break;
    }
    return false;
}

} // namespace Lichii
