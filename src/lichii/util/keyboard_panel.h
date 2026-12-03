// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <QStringList>
#include <QTimer>
#include "lichii/util/interaction_feedback.h"
#include <QWidget>

#include "lichii/util/keyboard_input.h"

class QHBoxLayout;
class QGridLayout;
class QLabel;
class QPushButton;
class QStackedWidget;
class FocusHalo;

namespace Lichii {

class KeyboardPanel final : public QWidget {
    Q_OBJECT

public:
    explicit KeyboardPanel(QWidget* parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void SetInputMode(KeyboardLanguage language, KeyboardMode mode, bool can_switch);
    void SetNumeric(bool numeric, bool decimal = false, bool negative = false,
                    const QString& decimal_separator = QStringLiteral("."));
    void SetSensitive(bool sensitive);
    void SetMultiline(bool multiline);
    void SetEditorState(bool can_delete, bool can_confirm);
    void SetLength(qsizetype length, qsizetype maximum);
    void SetComposition(const QString& preedit, const QStringList& candidates);
    void ReportCursorMove(bool moved);
    bool HandleControllerKey(Qt::Key key, bool repeated = false);
    bool IsRepeating() const;
    bool IsControllerMode() const;
    void BeginSession(bool controller);
    void SetControllerMode(bool active);
    bool CloseLanguagePicker();
    bool CancelLanguagePickerAt(const QPoint& global_position);

signals:
    void TextTyped(const QString& text);
    void SymbolTyped(const QString& text);
    void DeletePressed();
    void SpacePressed();
    void ReturnPressed();
    void CharacterPageChanged();
    void Confirmed(bool pointer);
    void Dismissed();
    void Cancelled();
    void CandidateChosen(int index);
    void CursorMoveRequested(Qt::Key key);
    void InputModeRequested(KeyboardMode mode);
    void LayoutRequested(KeyboardLanguage language);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class Page { Letters, Symbols, AccentOne, AccentTwo };
    enum class Shift { Off, Once, Locked };
    enum class Action { Text, Shift, Delete, Space, Return, Confirm };
    struct Key {
        QString label;
        Action action = Action::Text;
    };

    static constexpr int CandidateCount = 10;
    static constexpr int KeyboardRows = 4;
    static constexpr int KeyboardColumns = 11;

    QPushButton* MakeButton(const QString& name);
    void UpdateStyle();
    void UpdateInputModeLabel();
    void UpdateCandidates();
    void UpdateKeys();
    void UpdateShortcuts();
    QSize ScaledIconSize(int size) const;
    void UpdateIcons();
    void UpdateCandidateIcons();
    void UpdateFocusHalo();
    void OpenLanguagePicker();
    void PositionLanguagePicker();
    void ActivateTab(int index);
    void SetSymbolPalette(bool active);
    void UpdateGrid();
    void SetCharacter(int row, int column, const QString& text);
    void ActivateKey(const Key& key);
    void CycleShift();
    void SwitchPage(Page page);
    void ChangeCandidatePage(int step);
    void MoveCandidateFocus(int step);
    void FocusCandidate(int index);
    void SetControllerFocus(QPushButton* button);
    void RestoreControllerFocus();
    void MoveControllerFocus(Qt::Key key);
    void StopPointerRepeat();
    Page TabPage(int index) const;

    QPushButton* dismiss{};
    QWidget* candidate_strip{};
    QLabel* composition{};
    QLabel* length_counter{};
    QStackedWidget* footer_pages{};
    std::array<QLabel*, 3> shortcut_icons{};
    std::array<QLabel*, 2> candidate_step_icons{};
    std::array<QLabel*, 3> key_badges{};
    FocusHalo* halo{};
    QWidget* language_picker{};
    QPushButton* hovered_key{};
    std::array<QPushButton*, 5> language_buttons{};
    std::array<QPushButton*, 4> symbol_tabs{};
    std::array<QPushButton*, CandidateCount> candidate_buttons{};
    QPushButton* previous_candidates{};
    QPushButton* next_candidates{};
    QGridLayout* grid{};
    QHBoxLayout* bottom_keys{};
    QWidget* bottom_row{};
    std::array<std::array<QPushButton*, KeyboardColumns>, KeyboardRows + 1> key_buttons{};
    std::array<QPushButton*, 5> page_buttons{};
    QPushButton* backspace{};
    QPushButton* return_key{};
    QPushButton* confirm{};
    QPushButton* shift_key{};
    QPushButton* space{};
    QPushButton* globe{};
    QPushButton* controller_focus{};
    QPushButton* pointer_key{};
    QTimer pointer_repeat;
    bool pointer_repeated = false;
    bool controller_repeated = false;
    UiFeedback::NavigationBoundary navigation_boundary;
    bool controller_mode = false;

    KeyboardLanguage language = KeyboardLanguage::EnglishUS;
    KeyboardMode mode = KeyboardMode::Default;
    QString preedit;
    QStringList candidates;
    QString decimal_separator = QStringLiteral(".");
    QList<int> candidate_page_offsets{0, 0};
    int candidate_page = 0;
    bool numeric = false;
    bool can_switch_mode = false;
    bool decimal = false;
    bool negative = false;
    bool sensitive = false;
    bool symbol_palette = false;
    int symbol_page = 0;
    Shift shift = Shift::Off;
    Page page = Page::Letters;
};

} // namespace Lichii
