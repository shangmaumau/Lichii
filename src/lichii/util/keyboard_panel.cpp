// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <QApplication>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>

#include "lichii/util/focus_halo.h"
#include "lichii/util/keyboard_panel.h"
#include "lichii/util/interaction_feedback.h"
#include "lichii/util/input_repeat.h"

namespace Lichii {
using UiFeedback::Cue;
using UiFeedback::Play;
namespace {

class KeyboardButton final : public QPushButton {
public:
    using QPushButton::QPushButton;

protected:
    void paintEvent(QPaintEvent* event) override {
        QPushButton::paintEvent(event);
        if (objectName() == QStringLiteral("keyboardShift")) {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            QColor indicator = palette().color(QPalette::ButtonText);
            indicator.setAlpha(isEnabled() && property("oskCapsLocked").toBool() ? 255 : 46);
            painter.setBrush(indicator);
            painter.drawEllipse(QPointF(10, 8), 2.5, 2.5);
            return;
        }
        if (objectName() != QStringLiteral("keyboardPage") || !property("oskSelected").toBool()) {
            return;
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal span = std::min(fontMetrics().horizontalAdvance(text()), width() - 6);
        const qreal y = std::min(height() - 4.0, height() / 2.0 + fontMetrics().height() / 2.0 + 1);
        painter.setPen(QPen(palette().color(QPalette::ButtonText), 2, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF((width() - span) / 2.0, y), QPointF((width() + span) / 2.0, y));
    }
};

void SetStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
    if (widget->property(name) == value) {
        return;
    }
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

using CharacterRows = std::array<QStringView, 4>;

constexpr CharacterRows UsLetters{u"1234567890-", u"qwertyuiop/", u"asdfghjkl:'", u"zxcvbnm,.?!"};
constexpr CharacterRows UsShift{u"#[]$%^&*()_", u"QWERTYUIOP@", u"ASDFGHJKL;\"", u"ZXCVBNM<>+="};
constexpr CharacterRows UkShift{u"#£€$%^&*()_", u"QWERTYUIOP@", u"ASDFGHJKL;\"", u"ZXCVBNM<>+="};
constexpr CharacterRows ZhuyinLetters{u"ㄅㄉˇˋㄓˊ˙ㄚㄞㄢㄦ", u"ㄆㄊㄍㄐㄔㄗㄧㄛㄟㄣ，",
                                      u"ㄇㄋㄎㄑㄕㄘㄨㄜㄠㄤ。", u"ㄈㄌㄏㄒㄖㄙㄩㄝㄡㄥ？"};
constexpr CharacterRows Symbols{u"1234567890-", u"!@#$%^&*()_", u"~`=\\+{}|[]", u"<>;:\"',.?/"};
constexpr std::array<QStringView, 4> SymbolPages{
    u"?!¿¡,.@#%&-()[];:'‘’‚‛\\/{}•…\"“”„—<>«»←→↑↓⇒⇔~$¢€£¥₽₩ƒ¤|^",
    u"´`+−×÷=±∞√¬∀⊂⊃∴∵⌒µ№°′∂¹²³¼½¾∗♪♭♀♂○●◎□■◇◆△▲▽▼☆★♡♥©®™§¶†〒",
    u"αβγδεζηθικλμνξοπρστυφχψω",
    u"ΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩ",
};
constexpr QStringView AccentOneLower = u"àáâãäåæāăąçćċčðďǆǳèéêëēęěğġģħìíîïīįıĳķĺļľł";
constexpr QStringView AccentOneUpper = u"ÀÁÂÃÄÅÆĀĂĄÇĆĊČÐĎǅǲÈÉÊËĒĘĚĞĠĢĦÌÍÎÏĪĮİĲĶĹĻĽŁ";
constexpr QStringView AccentTwoLower = u"ñńņňòóôõöøœőōŕřšßśşþťțùúûüūůűųýÿźżž";
constexpr QStringView AccentTwoUpper = u"ÑŃŅŇÒÓÔÕÖØŒŐŌŔŘŠßŚŞÞŤȚÙÚÛÜŪŮŰŲÝŸŹŻŽ";

constexpr std::array SupportedLayouts{KeyboardLanguage::EnglishUK, KeyboardLanguage::EnglishUS,
                                      KeyboardLanguage::ChineseSimplified,
                                      KeyboardLanguage::ChineseTraditional};

QIcon OverlayIcon(QStringView name, bool dark) {
    return QIcon(
        QStringLiteral(":/overlay/%1%2.png").arg(name, dark ? QStringLiteral("_dark") : QString{}));
}

QPixmap KeyIconPixmap(const QIcon& icon, const QSize& size, qreal scale, bool enabled) {
    const auto source = icon.pixmap(size, scale);
    if (enabled || source.isNull()) {
        return source;
    }
    QPixmap muted(source.size());
    muted.setDevicePixelRatio(source.devicePixelRatio());
    muted.fill(Qt::transparent);
    QPainter painter(&muted);
    painter.setOpacity(0.44);
    painter.drawPixmap(0, 0, source);
    painter.end();
    return muted;
}

void SetKeyIcon(QPushButton* button, QIcon icon, const QSize& size) {
    icon.addPixmap(KeyIconPixmap(icon, size, button->devicePixelRatioF(), false), QIcon::Disabled);
    button->setIcon(icon);
    button->setIconSize(size);
}

constexpr int CandidateGap = 5;
constexpr int CandidatePadding = 14;
constexpr int CandidateMinWidth = 24;
constexpr int CandidateArrowWidth = 22;
constexpr int CandidateBadgeWidth = 18;

} // namespace

KeyboardPanel::KeyboardPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("lichiiKeyboardPanel"));
    setProperty(UiFeedback::PointerFeedbackManagedProperty, true);
    setAttribute(Qt::WA_StyledBackground);
    setAccessibleName(tr("On-screen keyboard"));
    if (parent) {
        window()->installEventFilter(this);
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(5);

    dismiss = MakeButton(QStringLiteral("keyboardDismiss"));
    dismiss->setToolTip(tr("Hide keyboard"));
    dismiss->setAccessibleName(dismiss->toolTip());
    connect(dismiss, &QPushButton::clicked, this, &KeyboardPanel::Dismissed);

    candidate_strip = new QWidget(this);
    candidate_strip->setObjectName(QStringLiteral("keyboardCandidateStrip"));
    candidate_strip->setAttribute(Qt::WA_StyledBackground);
    auto* candidate_row = new QHBoxLayout(candidate_strip);
    candidate_row->setContentsMargins(6, 2, 6, 2);
    candidate_row->setSpacing(CandidateGap);
    layout->addWidget(candidate_strip, 1);

    composition = new QLabel(candidate_strip);
    composition->setObjectName(QStringLiteral("keyboardComposition"));
    composition->setAlignment(Qt::AlignCenter);
    composition->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);

    previous_candidates = MakeButton(QStringLiteral("keyboardCandidate"));

    previous_candidates->setAccessibleName(tr("Previous candidate page (ZL / L2)"));
    previous_candidates->setToolTip(previous_candidates->accessibleName());
    previous_candidates->setFixedWidth(CandidateArrowWidth);
    previous_candidates->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    candidate_row->addWidget(previous_candidates);
    for (auto*& icon : candidate_step_icons) {
        icon = new QLabel(candidate_strip);
        icon->setFixedWidth(CandidateBadgeWidth);
        icon->setAlignment(Qt::AlignCenter);
    }
    candidate_step_icons[0]->setToolTip(tr("Previous candidate (L / L1)"));
    candidate_step_icons[1]->setToolTip(tr("Next candidate (R / R1)"));
    candidate_row->addWidget(candidate_step_icons[0]);
    candidate_row->addWidget(composition);
    connect(previous_candidates, &QPushButton::clicked, this, [this] { ChangeCandidatePage(-1); });

    for (int index = 0; index < CandidateCount; ++index) {
        auto* button = MakeButton(QStringLiteral("keyboardCandidate"));
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
        candidate_buttons[index] = button;
        candidate_row->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, index] {
            emit CandidateChosen(candidate_page_offsets[candidate_page] + index);
        });
    }

    next_candidates = MakeButton(QStringLiteral("keyboardCandidate"));

    next_candidates->setAccessibleName(tr("Next candidate page (ZR / R2)"));
    next_candidates->setToolTip(next_candidates->accessibleName());
    next_candidates->setFixedWidth(CandidateArrowWidth);
    next_candidates->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    candidate_row->addStretch(1);
    candidate_row->addWidget(candidate_step_icons[1]);
    candidate_row->addWidget(next_candidates);
    connect(next_candidates, &QPushButton::clicked, this, [this] { ChangeCandidatePage(1); });

    grid = new QGridLayout;
    grid->setSpacing(4);
    layout->addLayout(grid, 5);
    for (auto& row : key_buttons) {
        for (auto*& button : row) {
            button = MakeButton(QStringLiteral("keyboardKey"));
            button->setProperty("oskRepeat", true);
            connect(button, &QPushButton::clicked, this, [this, button] {
                const auto text = button->text();
                ActivateKey({text == QStringLiteral("&&") ? QStringLiteral("&") : text});
            });
        }
    }

    const auto add_action = [this](const QString& label, const QString& name, Action action) {
        auto* button = MakeButton(QStringLiteral("keyboardKey"));
        button->setText(label);
        button->setAccessibleName(name);
        button->setToolTip(name);
        connect(button, &QPushButton::clicked, this, [this, action] { ActivateKey({{}, action}); });
        return button;
    };
    backspace = add_action({}, tr("Backspace (B)"), Action::Delete);
    backspace->setEnabled(false);
    backspace->setProperty("oskRepeat", true);
    const auto new_line = tr("New line");
    return_key = add_action(new_line, new_line, Action::Return);
    return_key->setEnabled(false);
    confirm = add_action(tr("Done"), tr("Done (+)"), Action::Confirm);
    SetStyleProperty(confirm, "oskPrimary", true);

    bottom_row = new QWidget(this);
    bottom_row->setObjectName(QStringLiteral("keyboardBottomRow"));
    auto* bottom = bottom_keys = new QHBoxLayout(bottom_row);
    bottom->setSpacing(4);
    bottom->setContentsMargins(0, 0, 0, 0);
    globe = MakeButton(QStringLiteral("keyboardGlobe"));
    globe->setAccessibleName(tr("Switch keyboard language"));
    globe->setToolTip(globe->accessibleName());
    bottom->addWidget(globe, 2);
    connect(globe, &QPushButton::clicked, this, &KeyboardPanel::OpenLanguagePicker);
    shift_key = add_action({}, tr("Shift / Caps Lock (L3)"), Action::Shift);
    shift_key->setObjectName(QStringLiteral("keyboardShift"));
    bottom->addWidget(shift_key, 2);
    for (int i = 0; i < static_cast<int>(page_buttons.size()); ++i) {
        auto* button = MakeButton(QStringLiteral("keyboardPage"));
        page_buttons[i] = button;
        bottom->addWidget(button, 3);
        connect(button, &QPushButton::clicked, this, [this, i] { ActivateTab(i); });
    }
    space = add_action(tr("Space"), tr("Space (Y)"), Action::Space);
    space->setProperty("oskRepeat", true);
    bottom->addWidget(space, 6);

    pointer_repeat.setTimerType(Qt::PreciseTimer);
    connect(&pointer_repeat, &QTimer::timeout, this, [this] {
        if (!pointer_key || !pointer_key->isDown() || !pointer_key->isVisible() ||
            !pointer_key->isEnabled()) {
            StopPointerRepeat();
            return;
        }
        pointer_repeated = true;
        if (pointer_repeat.interval() != UiRepeat::IntervalMs) {
            pointer_repeat.setInterval(UiRepeat::IntervalMs);
        }
        // Send the repeat without changing the button's physical pressed state.
        pointer_key->clicked(false);
    });

    const std::array badge_keys{backspace, space, confirm};
    for (std::size_t i = 0; i < badge_keys.size(); ++i) {
        auto* badge = new QLabel(badge_keys[i]);
        badge->setAttribute(Qt::WA_TransparentForMouseEvents);
        badge->setAlignment(Qt::AlignCenter);
        key_badges[i] = badge;
    }

    footer_pages = new QStackedWidget(this);
    footer_pages->setObjectName(QStringLiteral("keyboardFooterPages"));
    footer_pages->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    footer_pages->setFixedHeight(30);
    auto* pointer_footer = new QWidget(footer_pages);
    pointer_footer->setObjectName(QStringLiteral("keyboardPointerFooter"));
    auto* pointer_layout = new QHBoxLayout(pointer_footer);
    pointer_layout->setContentsMargins(0, 0, 0, 0);
    pointer_layout->addStretch();
    pointer_layout->addWidget(dismiss);
    pointer_layout->addStretch();
    dismiss->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    dismiss->setFixedSize(44, 30);
    footer_pages->addWidget(pointer_footer);

    auto* shortcut_legend = new QWidget(footer_pages);
    shortcut_legend->setObjectName(QStringLiteral("keyboardShortcutLegend"));
    auto* shortcuts = new QHBoxLayout(shortcut_legend);
    shortcuts->setContentsMargins(0, 0, 2, 0);
    shortcuts->setSpacing(13);
    shortcuts->addStretch();
    const std::array captions{tr("Shift"), tr("Cancel"), tr("Select")};
    for (std::size_t i = 0; i < shortcut_icons.size(); ++i) {
        auto* item = new QWidget(shortcut_legend);
        auto* line = new QHBoxLayout(item);
        line->setSpacing(5);
        line->setContentsMargins(0, 0, 0, 0);
        shortcut_icons[i] = new QLabel(item);
        shortcut_icons[i]->setFixedSize(18, 20);
        shortcut_icons[i]->setAlignment(Qt::AlignCenter);
        line->addWidget(shortcut_icons[i]);
        auto* caption = new QLabel(captions[i], item);
        caption->setObjectName(QStringLiteral("keyboardShortcutCaption"));
        caption->setAlignment(Qt::AlignVCenter);
        line->addWidget(caption);
        shortcuts->addWidget(item);
    }
    footer_pages->addWidget(shortcut_legend);
    auto* footer = new QGridLayout;
    footer->setContentsMargins(0, 0, 0, 0);
    length_counter = new QLabel(this);
    length_counter->setObjectName(QStringLiteral("keyboardLengthCounter"));
    length_counter->setAttribute(Qt::WA_TransparentForMouseEvents);
    length_counter->hide();
    footer->addWidget(footer_pages, 0, 0);
    footer->addWidget(length_counter, 0, 0, Qt::AlignLeft | Qt::AlignVCenter);
    layout->addLayout(footer);

    language_picker = new QWidget(this);
    language_picker->setObjectName(QStringLiteral("keyboardLanguagePicker"));
    language_picker->setAttribute(Qt::WA_StyledBackground);
    auto* choices = new QVBoxLayout(language_picker);
    choices->setContentsMargins(7, 7, 7, 7);
    choices->setSpacing(3);
    const std::array names{QStringLiteral("English (UK)"), QStringLiteral("English (US)"),
                           QStringLiteral("简体中文"), QStringLiteral("繁體中文"), tr("Symbols")};
    for (std::size_t i = 0; i < language_buttons.size(); ++i) {
        auto* button = MakeButton(QStringLiteral("keyboardLanguage"));
        choices->addWidget(button);
        button->setText(names[i]);
        button->setCheckable(true);
        button->setAutoExclusive(true);
        language_buttons[i] = button;
        connect(button, &QPushButton::clicked, this, [this, i] {
            CloseLanguagePicker();
            if (i == SupportedLayouts.size()) {
                if (!symbol_palette) {
                    SetSymbolPalette(true);
                    Play(Cue::RadioSelect);
                }
                return;
            }
            SetSymbolPalette(false);
            emit LayoutRequested(SupportedLayouts[i]);
            SetControllerFocus(globe);
        });
    }
    language_picker->hide();
    halo = new FocusHalo(this);
    for (std::size_t i = 0; i < symbol_tabs.size(); ++i) {
        auto* button = MakeButton(QStringLiteral("keyboardPage"));
        button->setText(QString::number(i + 1));
        symbol_tabs[i] = button;
        connect(button, &QPushButton::clicked, this, [this, i, button] {
            if (symbol_page != static_cast<int>(i)) {
                symbol_page = static_cast<int>(i);
                UpdateKeys();
                Play(Cue::Option);
            }
            SetControllerFocus(button);
        });
    }

    UpdateStyle();
    UpdateInputModeLabel();
    UpdateCandidates();
    UpdateGrid();
    UpdateKeys();
}

QSize KeyboardPanel::sizeHint() const {
    return {680, numeric || sensitive ? 256 : 290};
}

QSize KeyboardPanel::minimumSizeHint() const {
    return {270, numeric || sensitive ? 170 : 210};
}

void KeyboardPanel::SetInputMode(KeyboardLanguage next_language, KeyboardMode next_mode,
                                 bool can_switch) {
    if (language == next_language && mode == next_mode && can_switch_mode == can_switch) {
        return;
    }
    language = next_language;
    mode = next_mode;
    can_switch_mode = can_switch;
    shift = Shift::Off;
    page = Page::Letters;
    SetComposition({}, {});
    UpdateInputModeLabel();
    UpdateKeys();
}

void KeyboardPanel::SetNumeric(bool numeric_, bool decimal_, bool negative_,
                               const QString& decimal_separator_) {
    if (numeric == numeric_ && decimal == decimal_ && negative == negative_ &&
        decimal_separator == decimal_separator_) {
        return;
    }
    const bool change_grid = numeric != numeric_;
    numeric = numeric_;
    decimal = decimal_;
    negative = negative_;
    decimal_separator = decimal_separator_;
    shift = Shift::Off;
    page = Page::Letters;
    SetControllerFocus(nullptr);
    if (change_grid) {
        UpdateGrid();
    }
    UpdateInputModeLabel();
    UpdateCandidates();
    UpdateKeys();
    updateGeometry();
}

void KeyboardPanel::SetSensitive(bool sensitive_) {
    if (sensitive == sensitive_) {
        return;
    }
    if (sensitive_) {
        SetComposition({}, {});
    }
    sensitive = sensitive_;
    SetControllerFocus(nullptr);
    UpdateInputModeLabel();
    UpdateCandidates();
    updateGeometry();
}

void KeyboardPanel::SetMultiline(bool enabled) {
    return_key->setEnabled(enabled);
    RestoreControllerFocus();
}

void KeyboardPanel::SetComposition(const QString& preedit_, const QStringList& candidates_) {
    if (sensitive || (preedit == preedit_ && candidates == candidates_)) {
        return;
    }
    preedit = preedit_;
    candidates = candidates_;
    candidate_page = 0;
    confirm->setText(preedit.isEmpty() ? tr("Done") : tr("Confirm"));
    SetStyleProperty(confirm, "oskPrimary", preedit.isEmpty());
    UpdateIcons();
    UpdateCandidates();
}

bool KeyboardPanel::HandleControllerKey(Qt::Key key, bool repeated) {
    const QScopedValueRollback repeat_guard(controller_repeated, repeated);
    if (!repeated) {
        navigation_boundary.Reset();
    }
    SetControllerMode(true);
    if (language_picker->isVisible()) {
        if (key == Qt::Key_Menu || key == Qt::Key_Cancel || key == Qt::Key_Escape) {
            CloseLanguagePicker();
            Play(Cue::Back);
        } else if (key == Qt::Key_Up || key == Qt::Key_Down) {
            const auto current = std::ranges::find(language_buttons, controller_focus);
            const auto index =
                current == language_buttons.end() ? 0 : current - language_buttons.begin();
            const auto next = std::clamp<qsizetype>(index + (key == Qt::Key_Up ? -1 : 1), 0,
                                                    language_buttons.size() - 1);
            if (controller_focus != language_buttons[next]) {
                SetControllerFocus(language_buttons[next]);
                navigation_boundary.Reset();
                Play(Cue::SelectionFocus);
            } else if (navigation_boundary.Arrive()) {
                Play(Cue::CursorError);
            }
        } else if ((key == Qt::Key_Left || key == Qt::Key_Right) && navigation_boundary.Arrive()) {
            Play(Cue::CursorError);
        } else if (key == Qt::Key_Enter || key == Qt::Key_Return) {
            if (controller_focus && controller_focus->parentWidget() == language_picker) {
                controller_focus->click();
            }
        }
        return true;
    }
    switch (key) {
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Left:
    case Qt::Key_Right:
        MoveControllerFocus(key);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (controller_focus && controller_focus->isVisible() && controller_focus->isEnabled()) {
            controller_focus->click();
        }
        return true;
    case Qt::Key_Escape:
    case Qt::Key_Backspace:
        ActivateKey({{}, Action::Delete});
        return true;
    case Qt::Key_Menu:
    case Qt::Key_Cancel:
        emit Cancelled();
        return true;
    case Qt::Key_Space:
        if (!numeric) {
            ActivateKey({{}, Action::Space});
        }
        return true;
    case Qt::Key_Shift:
        CycleShift();
        return true;
    case Qt::Key_F10:
        ActivateKey({{}, Action::Confirm});
        return true;
    case Qt::Key_Backtab:
    case Qt::Key_Tab:
        if (candidates.isEmpty() || !candidate_strip->isVisible()) {
            emit CursorMoveRequested(key == Qt::Key_Tab ? Qt::Key_Right : Qt::Key_Left);
        } else {
            MoveCandidateFocus(key == Qt::Key_Tab ? 1 : -1);
        }
        return true;
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        ChangeCandidatePage(key == Qt::Key_PageDown ? 1 : -1);
        return true;
    default:
        return false;
    }
}

void KeyboardPanel::ReportCursorMove(bool moved) {
    if (moved) {
        navigation_boundary.Reset();
        Play(Cue::CursorMove);
    } else if (navigation_boundary.Arrive()) {
        Play(Cue::CursorError);
    }
}

bool KeyboardPanel::IsRepeating() const {
    return controller_repeated || pointer_repeated;
}

bool KeyboardPanel::IsControllerMode() const {
    return controller_mode;
}

void KeyboardPanel::BeginSession(bool controller) {
    StopPointerRepeat();
    shift = Shift::Off;
    page = Page::Letters;
    SetSymbolPalette(false);
    CloseLanguagePicker();
    UpdateKeys();
    SetControllerMode(controller);
    SetControllerFocus(key_buttons.front().front());
}

void KeyboardPanel::SetEditorState(bool can_delete, bool can_confirm) {
    if (backspace->isEnabled() != can_delete || confirm->isEnabled() != can_confirm) {
        backspace->setEnabled(can_delete);
        confirm->setEnabled(can_confirm);
        UpdateIcons();
        RestoreControllerFocus();
    }
}

void KeyboardPanel::SetLength(qsizetype length, qsizetype maximum) {
    length_counter->setVisible(maximum > 0);
    if (maximum > 0) {
        length_counter->setText(QStringLiteral("%1/%2").arg(length).arg(maximum));
    }
}

bool KeyboardPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == window() && (event->type() == QEvent::ApplicationPaletteChange ||
                                event->type() == QEvent::PaletteChange)) {
        UpdateStyle();
    }
    auto* button = qobject_cast<QPushButton*>(watched);
    if (!button) {
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::Enter:
        hovered_key = language_picker && language_picker->isVisible() &&
                              button->parentWidget() != language_picker
                          ? nullptr
                          : button;
        UpdateFocusHalo();
        break;
    case QEvent::Leave:
        if (hovered_key == button) {
            hovered_key = nullptr;
            UpdateFocusHalo();
        }
        break;
    case QEvent::Resize:
        if (button == backspace || button == space || button == confirm) {
            UpdateIcons();
        }
        [[fallthrough]];
    case QEvent::Move:
    case QEvent::Show:
        if (button == controller_focus || button == hovered_key) {
            UpdateFocusHalo();
        }
        break;
    case QEvent::MouseButtonPress:
        if (button->isEnabled() && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            StopPointerRepeat();
            SetControllerMode(false);
            SetControllerFocus(button);
            if (button == backspace) {
                Play(Cue::DeleteFocus);
            } else if (button == shift_key || button == globe || button == return_key ||
                       std::ranges::find(page_buttons, button) != page_buttons.end()) {
                Play(Cue::OptionFocus);
            }
            if (button->property("oskRepeat").toBool()) {
                if (button != backspace && button != space) {
                    Play(Cue::KeyDown);
                }
                pointer_key = button;
                button->setDown(true);
                pointer_repeat.start(UiRepeat::DelayMs);
                button->clicked(false);
                return true;
            }
        }
        break;
    case QEvent::MouseMove:
        if (pointer_key == button &&
            !button->rect().contains(static_cast<QMouseEvent*>(event)->position().toPoint())) {
            StopPointerRepeat();
        }
        break;
    case QEvent::MouseButtonRelease:
        if (pointer_key == button && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            StopPointerRepeat();
            return true;
        }
        break;
    case QEvent::UngrabMouse:
    case QEvent::Hide:
        if (pointer_key == button) {
            StopPointerRepeat();
        }
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void KeyboardPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::ApplicationPaletteChange ||
        event->type() == QEvent::PaletteChange) {
        UpdateStyle();
    }
    QWidget::changeEvent(event);
}

void KeyboardPanel::resizeEvent(QResizeEvent* event) {
    UpdateCandidates();
    UpdateShortcuts();
    UpdateIcons();
    PositionLanguagePicker();
    QWidget::resizeEvent(event);
}

QPushButton* KeyboardPanel::MakeButton(const QString& name) {
    auto* button = new KeyboardButton(this);
    button->setObjectName(name);
    button->setAutoDefault(false);
    button->setDefault(false);
    button->setFocusPolicy(Qt::NoFocus);
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    button->installEventFilter(this);
    return button;
}

void KeyboardPanel::UpdateStyle() {
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    const auto color = [dark](const char* dark_color, const char* light_color) {
        return QString::fromLatin1(dark ? dark_color : light_color);
    };
    const auto stylesheet = QStringLiteral(R"(
QWidget#lichiiKeyboardPanel {
    background-color: %1;
    border: 1px solid %2;
    border-top-left-radius: 14px;
    border-top-right-radius: 14px;
}
QWidget#lichiiKeyboardPanel QPushButton {
    background-color: %3;
    border: 2px solid transparent;
    border-radius: 7px;
    color: %4;
    min-height: 0;
    padding: 0;
}
QWidget#keyboardCandidateStrip {
    background-color: %5;
    border-radius: 13px;
}
QWidget#keyboardLanguagePicker {
    background-color: %1;
    border: 1px solid %2;
    border-radius: 10px;
}
QWidget#keyboardLanguagePicker QPushButton {
    min-height: 23px;
    padding-left: 9px;
    text-align: left;
}
QWidget#keyboardLanguagePicker QPushButton:checked {
    background-color: %5;
    color: %6;
    font-weight: 600;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardKey {
    font-size: 17px;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardPage {
    font-weight: 600;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardPage[oskSelected="true"] {
    background-color: %3;
}
QWidget#keyboardBottomRow,
QWidget#keyboardFooterPages,
QWidget#keyboardPointerFooter,
QWidget#keyboardShortcutLegend,
QWidget#keyboardShortcutLegend QWidget,
QLabel#keyboardLengthCounter {
    background-color: transparent;
}
QWidget#lichiiKeyboardPanel QLabel#keyboardShortcutCaption {
    color: %4;
    font-size: 13px;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardDismiss {
    background-color: %3;
    font-weight: 600;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardCandidate,
QWidget#lichiiKeyboardPanel QLabel#keyboardComposition {
    background-color: %5;
    color: %4;
    border-radius: 7px;
}
QWidget#lichiiKeyboardPanel QPushButton:hover,
QWidget#lichiiKeyboardPanel QPushButton#keyboardDismiss:hover,
QWidget#lichiiKeyboardPanel QPushButton:pressed {
    background-color: %5;
}
QWidget#lichiiKeyboardPanel QPushButton[oskSelected="true"] {
    background-color: %5;
    color: %6;
}
QWidget#lichiiKeyboardPanel QPushButton[oskPrimary="true"] {
    background-color: %7;
    color: %8;
    font-weight: 600;
}
QWidget#lichiiKeyboardPanel QPushButton[oskPrimary="true"]:hover {
    background-color: %9;
}
QWidget#lichiiKeyboardPanel QPushButton:disabled,
QWidget#lichiiKeyboardPanel QPushButton#keyboardKey:disabled {
    background-color: %11;
    color: %10;
}
QWidget#lichiiKeyboardPanel QPushButton#keyboardCandidate:disabled {
    background-color: transparent;
}
)")
                                .arg(color("#1c1924", "#f5eff4"), color("#40364b", "#d8cbd5"),
                                     color("#2a2534", "#fffaff"), color("#f7eff7", "#2e2331"),
                                     color("#3b3045", "#e5d8e2"), color("#ffacd0", "#7c2f56"),
                                     color("#bd4c82", "#86335e"), color("#ffffff", "#ffffff"),
                                     color("#cc598f", "#9b4774"), color("#817489", "#a091a0"),
                                     color("#322b3a", "#e9e0e8"));
    if (styleSheet() != stylesheet) {
        setStyleSheet(stylesheet);
        UpdateIcons();
    }
}

void KeyboardPanel::UpdateInputModeLabel() {
    globe->setEnabled(!numeric && !sensitive);
    for (std::size_t i = 0; i < language_buttons.size(); ++i) {
        const bool is_symbols = i == SupportedLayouts.size();
        language_buttons[i]->setChecked(
            is_symbols ? symbol_palette : !symbol_palette && language == SupportedLayouts[i]);
    }
}

void KeyboardPanel::UpdateCandidates() {
    candidate_strip->setVisible(!numeric && !sensitive);
    const int preedit_width =
        preedit.isEmpty()
            ? 0
            : std::clamp(composition->fontMetrics().horizontalAdvance(preedit) + CandidatePadding,
                         30, std::clamp(width() / 5, 45, 122));
    composition->setFixedWidth(preedit_width);
    composition->setText(composition->fontMetrics().elidedText(preedit, Qt::ElideLeft,
                                                               std::max(0, preedit_width - 8)));
    composition->setAccessibleName(preedit);
    composition->setVisible(!preedit.isEmpty());

    const int capacity =
        std::clamp((width() - 125) / (can_switch_mode ? 70 : 95), 2, CandidateCount);
    const int fixed_width = 36 + 2 * (CandidateArrowWidth + CandidateBadgeWidth) + preedit_width;
    const int offered = std::max(CandidateMinWidth,
                                 width() - fixed_width - CandidateGap * (6 + (preedit_width != 0)));
    const auto metrics = candidate_buttons.front()->fontMetrics();
    const auto old_start = candidate_page_offsets[candidate_page];
    QList<int> widths;
    widths.reserve(candidates.size());
    candidate_page_offsets = {0};
    int used = 0;
    for (int index = 0; index < candidates.size(); ++index) {
        const auto key_width =
            std::clamp(metrics.horizontalAdvance(candidates[index]) + CandidatePadding,
                       CandidateMinWidth, offered);
        if (index - candidate_page_offsets.back() >= capacity || used + key_width > offered) {
            candidate_page_offsets.append(index);
            used = 0;
        }
        widths.append(key_width);
        used += key_width + CandidateGap;
    }
    candidate_page_offsets.append(static_cast<int>(candidates.size()));
    candidate_page =
        static_cast<int>(std::upper_bound(candidate_page_offsets.cbegin(),
                                          candidate_page_offsets.cend() - 1, old_start) -
                         candidate_page_offsets.cbegin() - 1);
    const int start = candidate_page_offsets[candidate_page];
    const int end = candidate_page_offsets[candidate_page + 1];
    previous_candidates->setEnabled(candidate_page > 0);
    next_candidates->setEnabled(end < candidates.size());
    UpdateCandidateIcons();
    for (int index = 0; index < CandidateCount; ++index) {
        auto* button = candidate_buttons[index];
        const auto candidate = start + index;
        const bool shown = candidate < end;
        button->setVisible(shown);
        if (shown) {
            const auto& word = candidates[candidate];
            const int key_width = widths[candidate];
            button->setFixedWidth(key_width);
            button->setText(metrics.elidedText(word, Qt::ElideRight, key_width - 8));
            button->setToolTip(word);
            button->setAccessibleName(word);
        }
    }
    if (controller_focus &&
        (!controller_focus->isEnabled() || !controller_focus->isVisibleTo(this))) {
        auto* first = candidate_buttons.front();
        if (controller_focus->parentWidget() == candidate_strip && first->isVisibleTo(this)) {
            SetControllerFocus(first);
        } else {
            SetControllerFocus(key_buttons.front().front());
        }
    }
}

void KeyboardPanel::UpdateGrid() {
    for (auto* button : {backspace, return_key, confirm}) {
        grid->removeWidget(button);
    }
    grid->removeWidget(bottom_row);
    grid->removeWidget(space);
    grid->removeWidget(globe);
    for (auto* tab : symbol_tabs) {
        grid->removeWidget(tab);
        tab->setVisible(symbol_palette && !numeric);
    }
    for (const auto& row : key_buttons) {
        for (auto* button : row) {
            grid->removeWidget(button);
        }
    }
    const int rows = KeyboardRows + (symbol_palette && !numeric ? 1 : 0);
    for (int row = 0; row <= KeyboardRows; ++row) {
        grid->setRowStretch(row, row < rows || (!numeric && row == rows) ? 1 : 0);
    }
    for (int column = 0; column <= KeyboardColumns + 1; ++column) {
        const auto function_column = KeyboardColumns + (symbol_palette ? 1 : 0);
        const int stretch =
            column > function_column                                                     ? 0
            : !numeric && (column == function_column || (symbol_palette && column == 0)) ? 2
                                                                                         : 1;
        grid->setColumnStretch(column, stretch);
    }

    for (int row = 0; row < rows; ++row) {
        const int count = numeric ? 3 : KeyboardColumns;
        for (int column = 0; column < count; ++column) {
            const int position = numeric ? 2 + column * 2 : column + (symbol_palette ? 1 : 0);
            grid->addWidget(key_buttons[row][column], row, position, 1, numeric ? 2 : 1);
        }
    }
    if (numeric) {
        grid->addWidget(backspace, 0, 8, 2, 2);
        grid->addWidget(confirm, 2, 8, 2, 2);
    } else if (symbol_palette) {
        for (int i = 0; i < static_cast<int>(symbol_tabs.size()); ++i) {
            grid->addWidget(symbol_tabs[i], i, 0);
        }
        grid->addWidget(globe, rows - 1, 0);
        const int side = KeyboardColumns + 1;
        grid->addWidget(backspace, 0, side);
        grid->addWidget(space, 1, side);
        grid->addWidget(return_key, 2, side);
        grid->addWidget(confirm, 3, side, 2, 1);
        globe->show();
        space->show();
    } else {
        if (globe->parentWidget() != bottom_row) {
            bottom_keys->insertWidget(0, globe, 2);
            bottom_keys->addWidget(space, 6);
            globe->show();
            space->show();
        }
        grid->addWidget(backspace, 0, KeyboardColumns);
        grid->addWidget(return_key, 1, KeyboardColumns, 2, 1);
        grid->addWidget(confirm, 3, KeyboardColumns, rows - 2, 1);
        grid->addWidget(bottom_row, rows, 0, 1, KeyboardColumns);
    }
    bottom_row->setVisible(!numeric && !symbol_palette);
    return_key->setVisible(!numeric);
}

void KeyboardPanel::UpdateKeys() {
    const bool shifted = shift != Shift::Off;
    auto rows = shifted ? (language == KeyboardLanguage::EnglishUK ? UkShift : UsShift) : UsLetters;
    if (can_switch_mode && mode != KeyboardMode::DirectLatin && page == Page::Letters && !shifted) {
        rows[2] = u"asdfghjkl:、";
        rows[3] = u"zxcvbnm，。?!";
    }
    if (mode == KeyboardMode::Zhuyin && page == Page::Letters) {
        rows = ZhuyinLetters;
        if (shifted) {
            rows[3] = u"ㄈㄌㄏㄒㄖㄙㄩㄝㄡㄥˉ";
        }
    }
    QStringView accents;
    if (page == Page::Symbols) {
        rows = Symbols;

    } else if (page == Page::AccentOne) {
        accents = shifted ? AccentOneUpper : AccentOneLower;
    } else if (page == Page::AccentTwo) {
        accents = shifted ? AccentTwoUpper : AccentTwoLower;
    }

    constexpr CharacterRows digits{u"123", u"456", u"789", u""};
    for (int row = 0; row < static_cast<int>(key_buttons.size()); ++row) {
        if (row >= KeyboardRows && !symbol_palette) {
            for (auto* button : key_buttons[row]) {
                button->hide();
            }
            continue;
        }
        for (int column = 0; column < KeyboardColumns; ++column) {
            QString text;
            if (symbol_palette) {
                const auto symbols = SymbolPages[symbol_page];
                const int index = row * KeyboardColumns + column;
                if (index < symbols.size()) {
                    text = symbols.sliced(index, 1).toString();
                }
            } else if (numeric && row == 3) {
                if (column == 0 && negative) {
                    text = QStringLiteral("-");
                } else if (column == 1) {
                    text = QStringLiteral("0");
                } else if (column == 2 && decimal) {
                    text = decimal_separator;
                }
            } else {
                const auto letters = numeric ? digits[row] : rows[row];
                if (accents.isEmpty() || numeric) {
                    if (column < letters.size()) {
                        text = letters.sliced(column, 1).toString();
                    }
                } else {
                    const int index = row * KeyboardColumns + column;
                    if (index < accents.size()) {
                        text = accents.sliced(index, 1).toString();
                    }
                }
            }
            SetCharacter(row, column, text);
        }
    }
    shift_key->setEnabled(!numeric && !symbol_palette && page != Page::Symbols);
    for (std::size_t i = 0; i < symbol_tabs.size(); ++i) {
        SetStyleProperty(symbol_tabs[i], "oskSelected", i == static_cast<std::size_t>(symbol_page));
    }
    constexpr std::array<QStringView, 5> letters{u"ABC", u"#+=", u"ÀÄÅ", u"ÑŃŅ", u""};
    constexpr std::array<QStringView, 5> simplified{u"拼音", u"五笔", u"英文", u"符号", u""};
    constexpr std::array<QStringView, 5> traditional{u"注音", u"拼音", u"五筆", u"英文", u"符號"};
    const bool is_traditional = language == KeyboardLanguage::ChineseTraditional;
    const auto& labels = !can_switch_mode ? letters : is_traditional ? traditional : simplified;
    const int offset = is_traditional ? 1 : 0;
    const int chinese_tab = page == Page::Symbols               ? 3 + offset
                            : mode == KeyboardMode::Zhuyin      ? 0
                            : mode == KeyboardMode::Wubi        ? 1 + offset
                            : mode == KeyboardMode::DirectLatin ? 2 + offset
                                                                : offset;
    bottom_keys->setStretchFactor(space, can_switch_mode && is_traditional ? 4 : 6);
    for (std::size_t i = 0; i < page_buttons.size(); ++i) {
        page_buttons[i]->setText(labels[i].toString());
        page_buttons[i]->setVisible(!labels[i].isEmpty());
        const bool active = can_switch_mode ? i == static_cast<std::size_t>(chinese_tab)
                                            : TabPage(static_cast<int>(i)) == page;
        SetStyleProperty(page_buttons[i], "oskSelected", active && !labels[i].isEmpty());
    }
    UpdateShortcuts();
    UpdateIcons();
    RestoreControllerFocus();
}

void KeyboardPanel::UpdateShortcuts() {
    shortcut_icons[0]->parentWidget()->setVisible(shift_key->isEnabled());
    for (auto* badge : key_badges) {
        badge->setVisible(controller_mode);
    }
}

QSize KeyboardPanel::ScaledIconSize(int size) const {
    const auto preferred = sizeHint();
    const qreal scale = std::clamp(std::min(qreal(width()) / preferred.width(),
                                            qreal(height()) / preferred.height()),
                                   0.5, 1.0);
    const int pixels = qRound(size * scale);
    return {pixels, pixels};
}

void KeyboardPanel::UpdateIcons() {
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    globe->setIcon(QIcon(dark ? QStringLiteral(":/keyboard/icons/globe_dark.png")
                              : QStringLiteral(":/keyboard/icons/globe.png")));
    globe->setIconSize(ScaledIconSize(20));
    SetKeyIcon(backspace, OverlayIcon(u"osk_button_backspace", !dark), ScaledIconSize(27));
    const auto shift_icon =
        OverlayIcon(shift == Shift::Off ? u"osk_button_shift" : u"osk_button_shift_on", dark);
    SetKeyIcon(shift_key, shift_icon, ScaledIconSize(23));
    shift_key->setProperty("oskCapsLocked", shift == Shift::Locked);
    shift_key->update();
    const auto chevron = [](const QString& direction) {
        return QIcon(QStringLiteral(":/keyboard/icons/chevron_%1.png").arg(direction));
    };
    SetKeyIcon(previous_candidates, chevron(QStringLiteral("left")), ScaledIconSize(13));
    SetKeyIcon(next_candidates, chevron(QStringLiteral("right")), ScaledIconSize(13));
    dismiss->setIcon(chevron(QStringLiteral("down")));
    dismiss->setIconSize(ScaledIconSize(24));
    constexpr std::array<QStringView, 3> guides{u"button_press_stick", u"button_X", u"button_A"};
    for (std::size_t i = 0; i < shortcut_icons.size(); ++i) {
        shortcut_icons[i]->setPixmap(
            OverlayIcon(guides[i], dark).pixmap(ScaledIconSize(i == 0 ? 18 : 16), devicePixelRatioF()));
    }
    UpdateCandidateIcons();
    constexpr std::array<QStringView, 3> badges{u"button_B", u"button_Y", u"button_plus"};
    for (std::size_t i = 0; i < key_badges.size(); ++i) {
        auto* badge = key_badges[i];
        const auto* key = badge->parentWidget();
        badge->setFixedSize(ScaledIconSize(14));
        badge->setPixmap(KeyIconPixmap(
            OverlayIcon(badges[i], key->property("oskPrimary").toBool() || dark),
            ScaledIconSize(13), devicePixelRatioF(), key->isEnabled()));
        badge->move(std::max(0, key->width() - badge->width() - ScaledIconSize(5).width()),
                    ScaledIconSize(4).height());
    }
}

void KeyboardPanel::UpdateCandidateIcons() {
    const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    const QSize size = ScaledIconSize(16);
    const auto scale = devicePixelRatioF();
    candidate_step_icons[0]->setPixmap(
        KeyIconPixmap(OverlayIcon(u"button_L", dark), size, scale, true));
    candidate_step_icons[1]->setPixmap(
        KeyIconPixmap(OverlayIcon(u"button_R", dark), size, scale, true));
}

void KeyboardPanel::SetCharacter(int row, int column, const QString& text) {
    auto* button = key_buttons[row][column];
    button->setText(text == QStringLiteral("&") ? QStringLiteral("&&") : text);
    button->setAccessibleName(text);
    const bool placeholder = symbol_palette || page == Page::Symbols;
    button->setVisible(!text.isEmpty() || placeholder);
    button->setEnabled(!text.isEmpty());
}

void KeyboardPanel::ActivateKey(const Key& key) {
    switch (key.action) {
    case Action::Text:
        if (shift == Shift::Once) {
            shift = Shift::Off;
            UpdateKeys();
        }
        if (symbol_palette || page == Page::Symbols) {
            emit SymbolTyped(key.label);
        } else {
            emit TextTyped(key.label);
        }
        break;
    case Action::Shift:
        CycleShift();
        break;
    case Action::Delete:
        if (backspace->isEnabled()) {
            emit DeletePressed();
        }
        break;
    case Action::Space:
        if (symbol_palette || page == Page::Symbols) {
            emit SymbolTyped(QStringLiteral(" "));
        } else {
            emit SpacePressed();
        }
        break;
    case Action::Return:
        if (return_key->isEnabled()) {
            emit ReturnPressed();
        }
        break;
    case Action::Confirm:
        if (confirm->isEnabled()) {
            emit Confirmed(!controller_mode);
        } else {
            Play(Cue::KeyboardError);
        }
        break;
    }
}

void KeyboardPanel::CycleShift() {
    if (shift_key->isEnabled()) {
        shift = static_cast<Shift>((static_cast<int>(shift) + 1) % 3);
        UpdateKeys();
        constexpr std::array cues{Cue::ShiftOff, Cue::ShiftOnce, Cue::ShiftLock};
        Play(cues[static_cast<std::size_t>(shift)]);
    }
}

void KeyboardPanel::SwitchPage(Page next) {
    emit CharacterPageChanged();
    page = next;
    shift = Shift::Off;
    UpdateKeys();
    for (int i = 0; i < static_cast<int>(page_buttons.size()); ++i) {
        if (TabPage(i) == page) {
            SetControllerFocus(page_buttons[i]);
            break;
        }
    }
}

KeyboardPanel::Page KeyboardPanel::TabPage(int index) const {
    return static_cast<Page>(index);
}

void KeyboardPanel::ChangeCandidatePage(int step) {
    if (!candidate_strip->isVisible() || candidates.isEmpty()) {
        return;
    }
    const int last = static_cast<int>(candidate_page_offsets.size()) - 2;
    const int next = std::clamp(candidate_page + step, 0, last);
    if (next != candidate_page) {
        FocusCandidate(candidate_page_offsets[next]);
    } else if (navigation_boundary.Arrive()) {
        Play(Cue::ScrollError);
    }
}

void KeyboardPanel::MoveCandidateFocus(int step) {
    if (!candidate_strip->isVisible() || candidates.isEmpty()) {
        return;
    }
    const int start = candidate_page_offsets[candidate_page];
    const int last = static_cast<int>(candidates.size() - 1);
    const auto current = std::ranges::find(candidate_buttons, controller_focus);
    const int next = current == candidate_buttons.end()
                         ? (step < 0 ? candidate_page_offsets[candidate_page + 1] - 1 : start)
                         : start + static_cast<int>(current - candidate_buttons.begin()) + step;
    if (next >= 0 && next <= last) {
        FocusCandidate(next);
    } else if (navigation_boundary.Arrive()) {
        Play(Cue::CursorError);
    }
}

void KeyboardPanel::FocusCandidate(int index) {
    const int next_page = static_cast<int>(
        std::upper_bound(candidate_page_offsets.cbegin(), candidate_page_offsets.cend(), index) -
        candidate_page_offsets.cbegin() - 1);
    const bool page_changed = next_page != candidate_page;
    if (page_changed) {
        candidate_page = next_page;
        UpdateCandidates();
    }
    auto* button = candidate_buttons[index - candidate_page_offsets[candidate_page]];
    if (page_changed || controller_focus != button) {
        navigation_boundary.Reset();
        SetControllerFocus(button);
        Play(page_changed ? Cue::CandidatePage : Cue::CandidateFocus);
    }
}

void KeyboardPanel::SetControllerFocus(QPushButton* button) {
    if (controller_focus != button) {
        if (controller_focus) {
            controller_focus->setProperty("oskFocus", false);
        }
        controller_focus = button;
    }
    if (controller_focus) {
        controller_focus->setProperty("oskFocus", controller_mode);
    }
    UpdateFocusHalo();
}

void KeyboardPanel::SetControllerMode(bool active) {
    if (controller_mode == active) {
        return;
    }
    controller_mode = active;
    footer_pages->setCurrentIndex(active ? 1 : 0);
    UpdateShortcuts();
    RestoreControllerFocus();
}

void KeyboardPanel::RestoreControllerFocus() {
    auto* focus = controller_focus;
    if (controller_mode && (!focus || !focus->isVisibleTo(this) || !focus->isEnabled())) {
        focus = key_buttons.front().front();
    }
    SetControllerFocus(focus);
}

void KeyboardPanel::MoveControllerFocus(Qt::Key key) {
    const bool horizontal = key == Qt::Key_Left || key == Qt::Key_Right;
    const int direction = key == Qt::Key_Left || key == Qt::Key_Up ? -1 : 1;
    const QRect current(controller_focus->mapTo(this, QPoint{}), controller_focus->size());
    const QPoint origin = current.center();
    const double threshold = 8.0 * (horizontal ? width() / 1280.0 : height() / 400.0);
    QPushButton* best = nullptr;
    int best_score = std::numeric_limits<int>::max();
    for (auto* button : findChildren<QPushButton*>()) {
        if (button == controller_focus || button == dismiss || !button->isVisible() ||
            !button->isEnabled()) {
            continue;
        }
        const QRect target(button->mapTo(this, QPoint{}), button->size());
        const QPoint delta = target.center() - origin;
        const int along = direction * (horizontal ? delta.x() : delta.y());
        if (along < threshold) {
            continue;
        }
        const int vertical_overlap =
            std::min(current.bottom(), target.bottom()) - std::max(current.top(), target.top()) + 1;
        if (horizontal && vertical_overlap * 2 < std::min(current.height(), target.height())) {
            continue;
        }
        const int across = std::abs(horizontal ? delta.y() : delta.x());
        const int gap = horizontal ? (direction < 0 ? current.left() - target.right()
                                                    : target.left() - current.right())
                                   : along;
        const int score = std::max(0, gap) + 3 * across;
        if (score < best_score) {
            best = button;
            best_score = score;
        }
    }
    if (!best) {
        if (navigation_boundary.Arrive()) {
            Play(Cue::CursorError);
        }
        return;
    }
    navigation_boundary.Reset();
    SetControllerFocus(best);
    if (best == backspace) {
        Play(Cue::DeleteFocus);
    } else if (best == confirm || best == return_key) {
        Play(Cue::FinishFocus);
    } else if (std::ranges::find(candidate_buttons, best) != candidate_buttons.end()) {
        Play(Cue::CandidateFocus);
    } else if (best->objectName() == QStringLiteral("keyboardKey") && best != shift_key &&
               best != space && best != globe) {
        Play(Cue::KeyFocus);
    } else {
        Play(Cue::OptionFocus);
    }
}

void KeyboardPanel::ActivateTab(int index) {
    const auto previous_page = page;
    const auto previous_mode = mode;
    if (!can_switch_mode) {
        SwitchPage(TabPage(index));
        if (previous_page != page) {
            Play(Cue::Option);
        }
        return;
    }
    const bool traditional = language == KeyboardLanguage::ChineseTraditional;
    const int letter_index = index - (traditional ? 1 : 0);
    if (letter_index == 3) {
        SwitchPage(Page::Symbols);
    } else {
        constexpr std::array modes{KeyboardMode::Default, KeyboardMode::Wubi,
                                   KeyboardMode::DirectLatin};
        const auto requested = letter_index < 0 ? KeyboardMode::Zhuyin : modes[letter_index];
        emit InputModeRequested(requested);
        if (mode == requested) {
            SwitchPage(Page::Letters);
        }
    }
    SetControllerFocus(page_buttons[index]);
    if (previous_page != page || previous_mode != mode) {
        Play(Cue::Option);
    }
}

void KeyboardPanel::SetSymbolPalette(bool active) {
    if (symbol_palette == active) {
        return;
    }
    symbol_palette = active;
    emit CharacterPageChanged();
    shift = Shift::Off;
    UpdateInputModeLabel();
    UpdateGrid();
    UpdateKeys();
    if (active) {
        SetControllerFocus(symbol_tabs[symbol_page]);
    } else {
        SetControllerFocus(globe);
    }
}

void KeyboardPanel::OpenLanguagePicker() {
    if (language_picker->isVisible()) {
        CloseLanguagePicker();
        return;
    }
    PositionLanguagePicker();
    language_picker->raise();
    language_picker->show();
    Play(Cue::OptionsOpen);
    const auto current = std::ranges::find(SupportedLayouts, language);
    const auto index = symbol_palette                      ? SupportedLayouts.size()
                       : current == SupportedLayouts.end() ? 0
                                                           : current - SupportedLayouts.begin();
    SetControllerFocus(language_buttons[index]);
}

bool KeyboardPanel::CloseLanguagePicker() {
    if (language_picker->isHidden()) {
        return false;
    }
    language_picker->hide();
    SetControllerFocus(globe);
    return true;
}

bool KeyboardPanel::CancelLanguagePickerAt(const QPoint& global_position) {
    if (!language_picker->isVisible() ||
        language_picker->rect().contains(language_picker->mapFromGlobal(global_position))) {
        return false;
    }
    CloseLanguagePicker();
    Play(Cue::Back);
    return true;
}

void KeyboardPanel::PositionLanguagePicker() {
    const QPoint origin = globe->mapTo(this, QPoint{});
    const int popup_width = std::clamp(width() - 24, 1, 200);
    const int popup_height = std::clamp(height() - 20, 1, 165);
    language_picker->setGeometry(std::clamp(origin.x(), 8, std::max(8, width() - popup_width - 8)),
                                 std::max(8, origin.y() - popup_height - 8), popup_width,
                                 popup_height);
}

void KeyboardPanel::UpdateFocusHalo() {
    auto* key = controller_mode ? controller_focus : hovered_key;
    if (!halo) {
        return;
    }
    if (key && key->isVisibleTo(this) && key->isEnabled()) {
        halo->ShowAround(QRect(key->mapTo(this, QPoint{}), key->size()), 6);
    } else {
        halo->hide();
    }
}

void KeyboardPanel::StopPointerRepeat() {
    if (pointer_key) {
        pointer_key->setDown(false);
    }
    pointer_repeat.stop();
    pointer_key = nullptr;
    pointer_repeated = false;
}

} // namespace Lichii
