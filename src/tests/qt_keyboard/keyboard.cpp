// SPDX-FileCopyrightText: Copyright 2026 Lichii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMainWindow>
#include <QMenuBar>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegion>
#include <QRegularExpressionValidator>
#include <QScrollArea>
#include <QScrollBar>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include "lichii/configuration/configure_navigation.h"
#include "lichii/util/controller_focus.h"
#include "lichii/util/interaction_feedback.h"
#include "lichii/util/keyboard_controller.h"
#include "lichii/util/keyboard_input.h"
#include "lichii/util/keyboard_overlay.h"
#include "lichii/util/keyboard_panel.h"
#include "lichii/util/pointer_feedback.h"
#include "ui_new_user_dialog.h"

using Lichii::KeyboardController;
using Lichii::KeyboardInput;
using Lichii::KeyboardLanguage;
using Lichii::KeyboardMode;
using Lichii::KeyboardPanel;

namespace {

namespace Focus = Lichii::ControllerFocus;

Settings::Language AmericanEnglish() {
    return Settings::Language::EnglishAmerican;
}

QRect InWindow(const QWidget& child, const QWidget& window) {
    return {child.mapTo(&window, QPoint{}), child.size()};
}

QPushButton* VisibleKey(KeyboardPanel& panel, const QString& text, bool include_disabled = false) {
    const auto keys = panel.findChildren<QPushButton*>();
    for (auto* key : keys) {
        if (key->isVisible() && (key->isEnabled() || include_disabled) && key->text() == text) {
            return key;
        }
    }
    return nullptr;
}

class GeometryChanges final : public QObject {
public:
    int count = 0;

private:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::Move || event->type() == QEvent::Resize) {
            ++count;
        }
        return false;
    }
};

} // namespace

class KeyboardTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    }

    void profileEditorTakesControllerFocusFromSettings() {
        KeyboardController keyboard(this, AmericanEnglish);
        QMainWindow main;
        main.show();
        QDialog settings(&main);
        settings.setWindowModality(Qt::ApplicationModal);
        settings.show();
        QDialog edit(&settings);
        Ui::NewUserDialog ui;
        ui.setupUi(&edit);
        ui.uuid->setReadOnly(true);
        ui.generate->setEnabled(false);
        ui.image->setFocusPolicy(Qt::NoFocus);
        ui.revert->setFocusPolicy(Qt::StrongFocus);
        ui.username->setFocus();
        edit.show();
        QCOMPARE(Focus::ResolveWindow(&edit, &settings, nullptr), &edit);
        QCOMPARE(Focus::ResolveWindow(&main, &settings, nullptr), &settings);
        QMenu popup(&edit);
        QCOMPARE(Focus::ResolveWindow(&settings, &settings, &popup), &edit);

        edit.open();
        QVERIFY(QTest::qWaitForWindowActive(&edit));
        QCOMPARE(QApplication::focusWidget(), ui.username);
        const auto controls = Focus::Controls(edit);
        QVERIFY(!controls.contains(ui.uuid));
        QVERIFY(!controls.contains(ui.generate));
        QVERIFY(!controls.contains(ui.image));
        QVERIFY(controls.contains(ui.revert));

        QVERIFY(keyboard.HandleControllerKey(&edit, Qt::Key_Enter));
        auto* panel = edit.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());
        ui.username->selectAll();
        panel->TextTyped(QStringLiteral("New name"));
        QCOMPARE(ui.username->text(), QStringLiteral("New name"));
        QVERIFY(keyboard.HandleControllerKey(&edit, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());
        QVERIFY(edit.isVisible());
        QCOMPARE(QApplication::focusWidget(), ui.username);

        QVERIFY(Focus::Move(edit, ui.username, Qt::Key_Down));
        auto* const avatar_row = QApplication::focusWidget();
        QVERIFY(avatar_row == ui.selectImage || avatar_row == ui.setAvatar || avatar_row == ui.revert);
        Focus::Focus(*ui.selectImage);
        QVERIFY(Focus::Move(edit, ui.selectImage, Qt::Key_Right));
        QCOMPARE(QApplication::focusWidget(), ui.setAvatar);
        QVERIFY(Focus::Move(edit, ui.setAvatar, Qt::Key_Right));
        QCOMPARE(QApplication::focusWidget(), ui.revert);
        QVERIFY(Focus::Move(edit, ui.revert, Qt::Key_Down));
        QVERIFY(ui.buttonBox->isAncestorOf(QApplication::focusWidget()));
        QVERIFY(Focus::SendKey(&edit, Qt::Key_Escape));
        QTRY_VERIFY(!edit.isVisible());
        QCOMPARE(Focus::ResolveWindow(QApplication::activeWindow(), &settings, nullptr), &settings);
    }

    void profileNicknameKeyboardUsesMainWindowWhenItFits() {
        KeyboardController keyboard(this, AmericanEnglish);
        QMainWindow main;
        main.resize(960, 700);
        main.show();
        QDialog settings(&main);
        settings.setWindowModality(Qt::ApplicationModal);
        settings.show();
        QDialog edit(&settings);
        Ui::NewUserDialog ui;
        ui.setupUi(&edit);
        ui.username->setProperty(Lichii::KeyboardOverlay::DockToMainWindowProperty, true);
        edit.move(main.mapToGlobal(QPoint(40, 60)));
        edit.open();
        ui.username->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&edit));

        QVERIFY(keyboard.HandleControllerKey(&edit, Qt::Key_Enter));
        auto* panel = edit.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(panel->isWindow());
        QCOMPARE(panel->width(), 900);
        QCOMPARE(panel->height(), panel->sizeHint().height());
        QCOMPARE(panel->mapToGlobal(QPoint(0, panel->height())).y(),
                 main.mapToGlobal(QPoint(0, main.height())).y());
        QVERIFY(!panel->geometry().intersects(
            QRect(ui.username->mapToGlobal(QPoint{}), ui.username->size())));
        QCOMPARE(QApplication::focusWidget(), ui.username);

        ui.username->selectAll();
        auto* key = VisibleKey(*panel, QStringLiteral("1"));
        QVERIFY(key);
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            // The offscreen plugin activates the tool window for a synthetic window click.
            QTest::mouseClick(key, Qt::LeftButton);
        } else {
            QTest::mouseClick(panel->windowHandle(), Qt::LeftButton, Qt::NoModifier,
                              key->mapTo(panel, key->rect().center()));
        }
        QCOMPARE(ui.username->text(), QStringLiteral("1"));
        QCOMPARE(QApplication::focusWidget(), ui.username);
        QVERIFY(keyboard.HandleControllerKey(&edit, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());
        QVERIFY(edit.isVisible());

        main.resize(540, main.height());
        QVERIFY(keyboard.HandleControllerKey(&edit, Qt::Key_Enter));
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(!panel->isWindow());
        auto* shift = panel->findChild<QPushButton*>(QStringLiteral("keyboardShift"));
        QVERIFY(shift);
        QVERIFY(shift->iconSize().width() < 23);
        edit.reject();
        QTRY_VERIFY(!panel->isVisible());
    }

    void controllerLeavesItemViewsAtTheirBoundary() {
        QDialog dialog;
        auto* layout = new QVBoxLayout(&dialog);
        auto* list = new QListWidget(&dialog);
        list->addItems({QStringLiteral("Avatar 1"), QStringLiteral("Avatar 2")});
        auto* choose = new QPushButton(QStringLiteral("Choose"), &dialog);
        layout->addWidget(list);
        layout->addWidget(choose);
        dialog.show();
        list->setCurrentRow(0);
        Focus::Focus(*list);
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        QVERIFY(Focus::MoveInControl(*list, Qt::Key_Down, false));
        QCOMPARE(list->currentRow(), 1);
        QVERIFY(Focus::MoveInControl(*list, Qt::Key_Down, true));
        QCOMPARE(QApplication::focusWidget(), list);
        QVERIFY(!Focus::MoveInControl(*list, Qt::Key_Down, false));
        QVERIFY(Focus::Move(dialog, list, Qt::Key_Down));
        QCOMPARE(QApplication::focusWidget(), choose);
    }

    void controllerPrefersTheVisualRowAcrossColumns() {
        QDialog dialog;
        QPushButton left(QStringLiteral("Left"), &dialog);
        QPushButton diagonal(QStringLiteral("Diagonal"), &dialog);
        QPushButton disabled(QStringLiteral("Disabled"), &dialog);
        QPushButton right(QStringLiteral("Right"), &dialog);
        left.setGeometry(10, 70, 100, 36);
        diagonal.setGeometry(152, 121, 100, 36);
        disabled.setGeometry(265, 70, 100, 36);
        right.setGeometry(580, 86, 100, 36);
        disabled.setEnabled(false);
        dialog.resize(710, 170);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        Focus::Focus(left);
        QVERIFY(Focus::Move(dialog, &left, Qt::Key_Right));
        QCOMPARE(QApplication::focusWidget(), &right);
        QVERIFY(Focus::Move(dialog, &right, Qt::Key_Left));
        QCOMPARE(QApplication::focusWidget(), &left);
    }

    void controllerRowWrapRequiresAFreshPress() {
        QCOMPARE(Focus::StepAcrossRow(1, 3, 1, true).index, 2);
        const auto held_right = Focus::StepAcrossRow(2, 3, 1, true);
        QCOMPARE(held_right.index, 2);
        QVERIFY(!held_right.wrapped);
        const auto pressed_right = Focus::StepAcrossRow(2, 3, 1, false);
        QCOMPARE(pressed_right.index, 0);
        QVERIFY(pressed_right.wrapped);
        const auto held_left = Focus::StepAcrossRow(0, 3, -1, true);
        QCOMPARE(held_left.index, 0);
        QVERIFY(!held_left.wrapped);
        const auto pressed_left = Focus::StepAcrossRow(0, 3, -1, false);
        QCOMPARE(pressed_left.index, 2);
        QVERIFY(pressed_left.wrapped);
        QVERIFY(!Focus::StepAcrossRow(0, 1, 1, false).wrapped);
    }

    void controllerNavigatesBothTabRowsAndTheConnectHeader() {
        QDialog dialog;
        QVBoxLayout layout(&dialog);
        QTabWidget outer(&dialog);
        QDialogButtonBox buttons(QDialogButtonBox::Ok, &dialog);
        layout.addWidget(&outer);
        layout.addWidget(&buttons);

        QWidget player;
        QVBoxLayout player_layout(&player);
        QGroupBox connect(QStringLiteral("Connect Controller"), &player);
        connect.setCheckable(true);
        QVBoxLayout connect_layout(&connect);
        QComboBox type(&connect);
        type.addItem(QStringLiteral("Pro Controller"));
        connect_layout.addWidget(&type);
        player_layout.addWidget(&connect);
        outer.addTab(&player, QStringLiteral("Player"));

        QTabWidget inner;
        QWidget debug;
        QWidget cpu;
        inner.addTab(&debug, QStringLiteral("Debug"));
        inner.addTab(&cpu, QStringLiteral("CPU"));
        outer.addTab(&inner, QStringLiteral("Advanced"));
        dialog.show();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        QCOMPARE(Focus::ShoulderTabBar(dialog, false), outer.tabBar());
        QVERIFY(!Focus::ShoulderTabBar(dialog, true));

        Focus::Focus(*outer.tabBar());
        QVERIFY(ConfigurationShared::NavigateSettings(Qt::Key_Down, outer, buttons));
        QCOMPARE(QApplication::focusWidget(), &connect);
        const auto header = Focus::ControlRect(connect);
        QVERIFY(!header.isEmpty());
        QVERIFY(header.bottom() < type.geometry().top());
        QVERIFY(ConfigurationShared::NavigateSettings(Qt::Key_Down, outer, buttons));
        QCOMPARE(QApplication::focusWidget(), &type);

        QVERIFY(Focus::StepTab(*Focus::ShoulderTabBar(dialog, false), 1));
        QCOMPARE(outer.currentIndex(), 1);
        QCOMPARE(Focus::ShoulderTabBar(dialog, true), inner.tabBar());
        QVERIFY(Focus::StepTab(*Focus::ShoulderTabBar(dialog, true), 1));
        QCOMPARE(inner.currentIndex(), 1);
        QCOMPARE(outer.currentIndex(), 1);
        QVERIFY(ConfigurationShared::NavigateSettings(Qt::Key_Up, outer, buttons));
        QCOMPARE(QApplication::focusWidget(), outer.tabBar());
        QVERIFY(ConfigurationShared::NavigateSettings(Qt::Key_Down, outer, buttons));
        QCOMPARE(QApplication::focusWidget(), inner.tabBar());
    }

    void controllerRevealsOffscreenControls() {
        QDialog dialog;
        auto* layout = new QVBoxLayout(&dialog);
        auto* scroll = new QScrollArea(&dialog);
        auto* content = new QWidget;
        auto* form = new QVBoxLayout(content);
        auto* top = new QPushButton(QStringLiteral("First"), content);
        auto* bottom = new QPushButton(QStringLiteral("Last"), content);
        form->addWidget(top);
        form->addSpacing(300);
        form->addWidget(bottom);
        scroll->setWidget(content);
        scroll->setWidgetResizable(true);
        layout->addWidget(scroll);
        dialog.resize(340, 170);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        Focus::Focus(*top);
        QCOMPARE(scroll->verticalScrollBar()->value(), 0);
        QVERIFY(Focus::Move(dialog, top, Qt::Key_Down));
        QCOMPARE(QApplication::focusWidget(), bottom);
        QVERIFY(scroll->verticalScrollBar()->value() > 0);
    }

    void controllerSelectsFilesInNestedQtPicker() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        for (const auto& name : {QStringLiteral("first.png"), QStringLiteral("second.png")}) {
            QFile file(folder.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
        }

        QDialog parent;
        parent.show();
        QFileDialog picker(&parent);
        picker.setOption(QFileDialog::DontUseNativeDialog);
        picker.setFileMode(QFileDialog::ExistingFile);
        picker.setViewMode(QFileDialog::List);
        picker.setDirectory(folder.path());
        picker.open();
        QVERIFY(QTest::qWaitForWindowActive(&picker));
        QCOMPARE(Focus::ResolveWindow(QApplication::activeWindow(), QApplication::activeModalWidget(),
                                      nullptr), &picker);
        auto* list = picker.findChild<QListView*>(QStringLiteral("listView"));
        QVERIFY(list && list->isVisible());
        QTRY_COMPARE(list->model()->rowCount(list->rootIndex()), 2);
        list->setCurrentIndex(list->model()->index(0, 0, list->rootIndex()));
        Focus::Focus(*list);
        QVERIFY(Focus::MoveInControl(*list, Qt::Key_Down, false));
        QCOMPARE(list->currentIndex().data().toString(), QStringLiteral("second.png"));
        QSignalSpy chosen(&picker, &QFileDialog::fileSelected);
        QVERIFY(Focus::SendKey(list, Qt::Key_Enter));
        QTRY_COMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().toString(), folder.filePath(QStringLiteral("second.png")));
    }

    void dictionaries() {
        const QStringList names{QStringLiteral("en-US"),       QStringLiteral("en-GB"),
                                QStringLiteral("zh-Hans"),     QStringLiteral("zh-Hant"),
                                QStringLiteral("wubi-Hans"),   QStringLiteral("wubi-Hant"),
                                QStringLiteral("zhuyin-Hant"), QStringLiteral("ja")};
        for (const auto& name : names) {
            QFile resource(QStringLiteral(":/keyboard/dictionaries/%1.bin").arg(name));
            QVERIFY(resource.open(QIODevice::ReadOnly));
            QVERIFY2(resource.size() > 10000, qPrintable(name));
        }
    }

    void phrases_data() {
        QTest::addColumn<int>("language");
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("keys");
        QTest::addColumn<QString>("candidate");
        auto row = [](const char* name, KeyboardLanguage language, const QString& keys,
                      const QString& candidate, KeyboardMode mode = KeyboardMode::Default) {
            QTest::newRow(name) << static_cast<int>(language) << static_cast<int>(mode) << keys
                                << candidate;
        };
        row("US color", KeyboardLanguage::EnglishUS, QStringLiteral("colo"),
            QStringLiteral("color"));
        row("UK colour", KeyboardLanguage::EnglishUK, QStringLiteral("colo"),
            QStringLiteral("colour"));
        row("simplified hello", KeyboardLanguage::ChineseSimplified, QStringLiteral("nihao"),
            QStringLiteral("你好"));
        row("simplified Chinese", KeyboardLanguage::ChineseSimplified, QStringLiteral("zhongwen"),
            QStringLiteral("中文"));
        row("traditional study", KeyboardLanguage::ChineseTraditional, QStringLiteral("xuexi"),
            QStringLiteral("學習"));
        row("abbreviated hello", KeyboardLanguage::ChineseSimplified, QStringLiteral("nhao"),
            QStringLiteral("你好"));
        row("apostrophe", KeyboardLanguage::ChineseSimplified, QStringLiteral("xi'an"),
            QStringLiteral("西安"));
        row("three-character phrase", KeyboardLanguage::ChineseSimplified,
            QStringLiteral("zhongguoren"), QStringLiteral("中国人"));
        row("four-character phrase", KeyboardLanguage::ChineseTraditional,
            QStringLiteral("rengongzhineng"), QStringLiteral("人工智能"));
        row("common short sentence", KeyboardLanguage::ChineseTraditional,
            QStringLiteral("woxiangwanyouxi"), QStringLiteral("我想玩遊戲"));
        row("composed simplified sentence", KeyboardLanguage::ChineseSimplified,
            QStringLiteral("woxihuanzhongwengequ"), QStringLiteral("我喜欢中文歌曲"));
        row("composed traditional sentence", KeyboardLanguage::ChineseTraditional,
            QStringLiteral("woxihuanzhongwengequ"), QStringLiteral("我喜歡中文歌曲"));
        row("wubi two characters", KeyboardLanguage::ChineseSimplified, QStringLiteral("jney"),
            QStringLiteral("电脑"), KeyboardMode::Wubi);
        row("wubi three characters", KeyboardLanguage::ChineseSimplified, QStringLiteral("klww"),
            QStringLiteral("中国人"), KeyboardMode::Wubi);
        row("wubi four characters", KeyboardLanguage::ChineseTraditional, QStringLiteral("watc"),
            QStringLiteral("人工智能"), KeyboardMode::Wubi);
        row("wubi simplified short sentence", KeyboardLanguage::ChineseSimplified,
            QStringLiteral("tsgc"), QStringLiteral("我想玩游戏"), KeyboardMode::Wubi);
        row("wubi traditional short sentence", KeyboardLanguage::ChineseTraditional,
            QStringLiteral("tsgh"), QStringLiteral("我想玩遊戲"), KeyboardMode::Wubi);
        row("Japanese Japan", KeyboardLanguage::Japanese, QStringLiteral("nihon"),
            QStringLiteral("日本"));
    }

    void phrases() {
        QFETCH(int, language);
        QFETCH(int, mode);
        QFETCH(QString, keys);
        QFETCH(QString, candidate);
        KeyboardInput input;
        input.SetLanguage(static_cast<KeyboardLanguage>(language));
        input.SetMode(static_cast<KeyboardMode>(mode));
        QString text;
        for (QChar key : keys) {
            const QString letter(key);
            text += input.Feed(letter);
        }
        const int index = static_cast<int>(input.Candidates().indexOf(candidate));
        QVERIFY2(index >= 0, qPrintable(input.Candidates().join(QStringLiteral(" | "))));
        text += input.AcceptCandidate(index);
        QCOMPARE(text.trimmed(), candidate);
        QVERIFY(input.Preedit().isEmpty());
    }

    void zhuyinWordsAndTones() {
        KeyboardInput input;
        input.SetLanguage(KeyboardLanguage::ChineseTraditional);
        input.SetMode(KeyboardMode::Zhuyin);
        QCOMPARE(input.Feed(u"ㄒㄩㄝˊㄒㄧˊ"), QString{});
        QVERIFY(input.Candidates().contains(QStringLiteral("學習")));
        input.Reset();
        QCOMPARE(input.Feed(u"ㄋㄧˇㄏㄠˇ"), QString{});
        const int hello = static_cast<int>(input.Candidates().indexOf(QStringLiteral("你好")));
        QVERIFY(hello >= 0);
        QCOMPARE(input.AcceptCandidate(hello), QStringLiteral("你好"));
        input.Feed(u"˙ㄇㄚ");
        QVERIFY(input.Candidates().contains(QStringLiteral("嗎")));
        input.Reset();
        input.Feed(u"ㄇㄚ ");
        QCOMPARE(input.Preedit(), QStringLiteral("ㄇㄚˉ"));
        QVERIFY(!input.Candidates().contains(QStringLiteral("嗎")));
    }

    void chineseCapsKeepsConversionAndOriginalSpelling() {
        KeyboardInput input;
        input.SetLanguage(KeyboardLanguage::ChineseSimplified);
        QCOMPARE(input.Feed(u"NIHAOX"), QString{});
        QVERIFY(input.Candidates().contains(QStringLiteral("你好")));
        QCOMPARE(input.Candidates().back(), QStringLiteral("NIHAOX"));
        QCOMPARE(input.AcceptCandidate(static_cast<int>(input.Candidates().size()) - 1),
                 QStringLiteral("NIHAOX"));
        QVERIFY(input.Preedit().isEmpty());

        input.SetMode(KeyboardMode::Wubi);
        QCOMPARE(input.Feed(u"WQVB"), QString{});
        QVERIFY(input.Candidates().contains(QStringLiteral("你好")));
        QCOMPARE(input.Candidates().back(), QStringLiteral("WQVB"));
    }

    void pinyinPrefixSelectionPreservesTheRemainingCode() {
        KeyboardInput input;
        input.SetLanguage(KeyboardLanguage::ChineseSimplified);
        QCOMPARE(input.Feed(u"nihaox"), QString{});
        const auto index = input.Candidates().indexOf(QStringLiteral("你好"));
        QVERIFY(index >= 0);
        QCOMPARE(input.AcceptCandidate(static_cast<int>(index)), QStringLiteral("你好"));
        QCOMPARE(input.Preedit(), QStringLiteral("x"));
        QCOMPARE(input.Feed(u"iexie "), QStringLiteral("谢谢"));
        QVERIFY(input.Preedit().isEmpty());
    }

    void moveOnlyWhenCovered() {
        KeyboardController keyboard(this, AmericanEnglish);
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* top = new QLineEdit(&window);
        auto* bottom = new QLineEdit(&window);
        layout->addWidget(top);
        layout->addStretch(1);
        layout->addWidget(bottom);
        window.resize(760, 630);
        window.show();
        top->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const QRect baseline_top = InWindow(*top, window);
        const QRect baseline_bottom = InWindow(*bottom, window);
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible() && panel->geometry().bottom() == window.height() - 1);
        QCOMPARE(InWindow(*top, window), baseline_top);
        keyboard.Dismiss();
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(InWindow(*top, window), baseline_top);
        QCOMPARE(InWindow(*bottom, window), baseline_bottom);

        bottom->setFocus();
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->isVisible() && panel->geometry().bottom() == window.height() - 1);
        QVERIFY(InWindow(*bottom, window).bottom() < panel->geometry().top());
        keyboard.HandleControllerKey(&window, Qt::Key_F10);
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(InWindow(*bottom, window), baseline_bottom);
    }

    void nativeInputDialogRestoresSize() {
        KeyboardController keyboard(this, AmericanEnglish);
        QInputDialog window;
        window.setLabelText(QStringLiteral("Profile name"));
        window.setTextValue(QStringLiteral("Player"));
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto* editor = window.findChild<QLineEdit*>();
        QVERIFY(editor);
        editor->setFocus();
        const auto original_geometry = window.geometry();
        const auto original_maximum = window.maximumSize();
        const auto original_constraint = window.layout()->sizeConstraint();

        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible() && panel->geometry().bottom() == window.height() - 1);
        QVERIFY(panel->height() >= panel->minimumSizeHint().height());
        QVERIFY(InWindow(*editor, window).bottom() < panel->geometry().top());

        keyboard.Dismiss();
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(window.geometry(), original_geometry);
        QCOMPARE(window.maximumSize(), original_maximum);
        QCOMPARE(window.layout()->sizeConstraint(), original_constraint);
    }

    void mouseAndControllerInput() {
        KeyboardController keyboard(this, AmericanEnglish);
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* text = new QLineEdit(&window);
        text->setText(QStringLiteral("replace"));
        layout->addWidget(text);
        layout->addStretch(1);
        window.resize(760, 550);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTest::mouseClick(text, Qt::LeftButton);
        QTRY_VERIFY(keyboard.IsOpenFor(&window));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        text->selectAll();
        auto* key = VisibleKey(*panel, QStringLiteral("q"));
        QVERIFY(key);
        QTest::mouseClick(key, Qt::LeftButton);
        QCOMPARE(text->text(), QStringLiteral("q"));
        QCOMPARE(QApplication::focusWidget(), text);
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Escape));
        QCOMPARE(text->text(), QString{});
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());
    }

    void shoulderButtonsSelectAndPageCandidates() {
        KeyboardPanel panel;
        panel.resize(480, 315);
        panel.SetInputMode(KeyboardLanguage::ChineseSimplified, Lichii::KeyboardMode::Default,
                           true);
        panel.BeginSession(true);
        panel.show();
        QSignalSpy selected(&panel, &KeyboardPanel::CandidateChosen);
        const auto press = [&](Qt::Key key) { QVERIFY(panel.HandleControllerKey(key)); };
        press(Qt::Key_PageDown);
        press(Qt::Key_Tab);
        auto* first_key = VisibleKey(panel, QStringLiteral("1"));
        QVERIFY(first_key && first_key->property("oskFocus").toBool());

        QStringList candidates;
        for (int i = 0; i < 18; ++i) {
            candidates.append(QStringLiteral("C%1").arg(i));
        }
        panel.SetComposition(QStringLiteral("c"), candidates);
        auto* first_candidate = VisibleKey(panel, QStringLiteral("C0"));
        auto* second_candidate = VisibleKey(panel, QStringLiteral("C1"));
        QVERIFY(first_candidate && second_candidate);
        QTRY_COMPARE(second_candidate->geometry().left() - first_candidate->geometry().right() - 1,
                     5);

        press(Qt::Key_Tab);
        press(Qt::Key_Enter);
        QCOMPARE(selected.takeLast().first().toInt(), 0);
        for (int i = 0; i < 5; ++i) {
            press(Qt::Key_Tab);
        }
        press(Qt::Key_Enter);
        QCOMPARE(selected.takeLast().first().toInt(), 5);
        press(Qt::Key_Backtab);
        press(Qt::Key_Enter);
        QCOMPARE(selected.takeLast().first().toInt(), 4);
        press(Qt::Key_PageDown);
        press(Qt::Key_PageDown);
        press(Qt::Key_Enter);
        QCOMPARE(selected.takeLast().first().toInt(), 10);
        press(Qt::Key_PageUp);
        press(Qt::Key_Enter);
        QCOMPARE(selected.takeLast().first().toInt(), 5);
    }

    void sentenceCandidatesHaveRoomAcrossPages() {
        KeyboardPanel panel;
        panel.resize(430, 315);
        panel.SetInputMode(KeyboardLanguage::ChineseSimplified, KeyboardMode::Default, true);
        panel.BeginSession(true);
        panel.show();
        const QStringList candidates{
            QStringLiteral("First full phrase candidate"),
            QStringLiteral("Second full phrase candidate"),
            QStringLiteral("Third full phrase candidate"),
        };
        const auto has_candidate = [&panel](const QString& word) {
            return std::ranges::any_of(panel.findChildren<QPushButton*>(),
                                      [&word](const QPushButton* button) {
                                          return button->isVisible() && button->isEnabled() &&
                                                 button->accessibleName() == word;
                                      });
        };
        panel.SetComposition(QStringLiteral("sentence"), candidates);
        QVERIFY(has_candidate(candidates[0]));
        QVERIFY(!has_candidate(candidates[1]));
        QSignalSpy selected(&panel, &KeyboardPanel::CandidateChosen);
        QVERIFY(panel.HandleControllerKey(Qt::Key_PageDown));
        QVERIFY(has_candidate(candidates[1]));
        QVERIFY(panel.HandleControllerKey(Qt::Key_Tab));
        QVERIFY(has_candidate(candidates[2]));
        QVERIFY(panel.HandleControllerKey(Qt::Key_Enter));
        QCOMPARE(selected.takeLast().first().toInt(), 2);
    }

    void shouldersMoveEditorCursorWithoutCandidates() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QLineEdit editor;
        editor.resize(780, 500);
        editor.setText(QStringLiteral("用户"));
        editor.show();
        editor.setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Enter));
        editor.end(false);
        cues.clear();

        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Backtab));
        QCOMPARE(editor.cursorPosition(), 1);
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Tab));
        QCOMPARE(editor.cursorPosition(), 2);
        QCOMPARE(editor.text(), QStringLiteral("用户"));
        QCOMPARE(cues, (QList{Cue::CursorMove, Cue::CursorMove}));

        editor.clear();
        cues.clear();
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Backtab));
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Backtab, true));
        QCOMPARE(editor.cursorPosition(), 0);
        QVERIFY(editor.text().isEmpty());
        QCOMPARE(cues, QList{Cue::CursorError});
    }

    void switchKeyboardControls() {
        KeyboardController keyboard(this, AmericanEnglish);
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(760, 550);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        const auto press = [&](Qt::Key key) { return keyboard.HandleControllerKey(&window, key); };
        QVERIFY(press(Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(press(Qt::Key_Left));
        auto* one = VisibleKey(*panel, QStringLiteral("1"));
        QVERIFY(one && one->property("oskFocus").toBool());
        QVERIFY(press(Qt::Key_Enter));
        QVERIFY(press(Qt::Key_Space));
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(press(Qt::Key_Enter));
        QCOMPARE(editor->text(), QStringLiteral("1 #"));
        QVERIFY(VisibleKey(*panel, QStringLiteral("q")));
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(press(Qt::Key_Enter));
        QVERIFY(press(Qt::Key_Enter));
        QCOMPARE(editor->text(), QStringLiteral("1 ###"));

        auto* symbols = VisibleKey(*panel, QStringLiteral("#+="));
        QVERIFY(symbols);
        QTest::mouseClick(symbols, Qt::LeftButton);
        QVERIFY(symbols->property("oskSelected").toBool());
        QVERIFY(press(Qt::Key_Enter));
        QVERIFY(symbols->property("oskFocus").toBool());
        QVERIFY(press(Qt::Key_Escape));
        QCOMPARE(editor->text(), QStringLiteral("1 ##"));
        QVERIFY(press(Qt::Key_Menu));
        QTRY_VERIFY(!panel->isVisible());
        QVERIFY(editor->text().isEmpty());
    }

    void pointerRepeatDoesNotTypeOnRelease() {
        KeyboardPanel panel;
        panel.resize(700, 300);
        panel.show();
        QSignalSpy typed(&panel, &KeyboardPanel::TextTyped);
        auto* key = VisibleKey(panel, QStringLiteral("1"));
        QVERIFY(key);
        QTest::mousePress(key, Qt::LeftButton);
        QVERIFY(typed.isEmpty());
        QTRY_VERIFY(typed.size() > 0);
        const auto repeated = typed.size();
        QTest::mouseRelease(key, Qt::LeftButton);
        QCOMPARE(typed.size(), repeated);
        QVERIFY(!key->isDown());
        QTest::mouseClick(key, Qt::LeftButton);
        QCOMPARE(typed.size(), repeated + 1);
    }

    void bottomRowFocusAndCapsLock() {
        KeyboardPanel panel;
        panel.resize(840, 315);
        panel.SetInputMode(KeyboardLanguage::ChineseSimplified, KeyboardMode::Default, true);
        panel.BeginSession(true);
        panel.show();
        auto* pinyin = VisibleKey(panel, QStringLiteral("拼音"));
        auto* shift = panel.findChild<QPushButton*>(QStringLiteral("keyboardShift"));
        auto* space = VisibleKey(panel, QStringLiteral("Space"));
        QVERIFY(pinyin && shift && space);
        QTest::mouseClick(pinyin, Qt::LeftButton);
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left));
        QVERIFY(shift->property("oskFocus").toBool());
        QVERIFY(panel.HandleControllerKey(Qt::Key_Enter));
        const auto once = shift->icon().pixmap(20, 20).toImage();
        const auto once_indicator = shift->grab(QRect(7, 5, 6, 6)).toImage();
        QVERIFY(!once.isNull());
        QVERIFY(!shift->property("oskCapsLocked").toBool());
        QVERIFY(panel.HandleControllerKey(Qt::Key_Shift));
        const auto locked = shift->icon().pixmap(20, 20).toImage();
        QCOMPARE(locked, once);
        QVERIFY(shift->property("oskCapsLocked").toBool());
        QVERIFY(shift->grab(QRect(7, 5, 6, 6)).toImage() != once_indicator);
        QVERIFY(VisibleKey(panel, QStringLiteral("<")));
        for (int i = 0; i < 5; ++i) {
            QVERIFY(panel.HandleControllerKey(Qt::Key_Right));
        }
        QVERIFY(space->property("oskFocus").toBool());
        QSignalSpy spaces(&panel, &KeyboardPanel::SpacePressed);
        QVERIFY(panel.HandleControllerKey(Qt::Key_Enter));
        QCOMPARE(spaces.size(), 1);
    }

    void inputModeKeepsSearchAndKeyboardGeometry() {
        KeyboardController keyboard(this, AmericanEnglish);
        QMainWindow window;
        auto* host = new QWidget(&window);
        window.setCentralWidget(host);
        auto* content = new QWidget(host);
        content->setProperty(Lichii::KeyboardOverlay::PanSurfaceProperty, true);
        auto* layout = new QVBoxLayout(content);
        auto* library = new QWidget(content);
        auto* search_row = new QWidget(content);
        auto* row_layout = new QHBoxLayout(search_row);
        auto* search = new QLineEdit(search_row);
        auto* results = new QLabel(QStringLiteral("0"), search_row);
        row_layout->addWidget(search, 1);
        row_layout->addWidget(results);
        layout->addWidget(library, 1);
        layout->addWidget(search_row);
        window.resize(860, 540);
        window.show();
        content->setGeometry(host->rect());
        search->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto original_search = InWindow(*search, window);

        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_COMPARE(panel->geometry().bottom(), window.rect().bottom());
        QVERIFY(InWindow(*search, window).bottom() < original_search.bottom());
        const auto keyboard_geometry = panel->geometry();
        const auto search_geometry = search->geometry();
        const auto library_geometry = library->geometry();
        auto* dismiss = panel->findChild<QPushButton*>(QStringLiteral("keyboardDismiss"));
        QVERIFY(dismiss);
        QList<QPair<QPushButton*, QRect>> key_positions;
        for (auto* key : panel->findChildren<QPushButton*>()) {
            if (key->isVisible()) {
                key_positions.emplaceBack(key, QRect(key->mapTo(panel, QPoint{}), key->size()));
            }
        }
        GeometryChanges geometry_changes;
        panel->installEventFilter(&geometry_changes);
        search->installEventFilter(&geometry_changes);
        library->installEventFilter(&geometry_changes);

        for (int i = 0; i < 3; ++i) {
            keyboard.UseNonControllerInput(&window);
            QVERIFY(dismiss->isVisible());
            QCoreApplication::processEvents();
            QCOMPARE(dismiss->visibleRegion(), QRegion(dismiss->rect()));
            QCOMPARE(panel->geometry(), keyboard_geometry);
            QCOMPARE(search->geometry(), search_geometry);
            QCOMPARE(library->geometry(), library_geometry);
            for (const auto& [key, geometry] : key_positions) {
                QCOMPARE(QRect(key->mapTo(panel, QPoint{}), key->size()), geometry);
            }

            QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Right));
            QVERIFY(!dismiss->isVisible());
            QCoreApplication::processEvents();
            QCOMPARE(panel->geometry(), keyboard_geometry);
            QCOMPARE(search->geometry(), search_geometry);
            QCOMPARE(library->geometry(), library_geometry);
            for (const auto& [key, geometry] : key_positions) {
                QCOMPARE(QRect(key->mapTo(panel, QPoint{}), key->size()), geometry);
            }
        }
        QCOMPARE(geometry_changes.count, 0);
        const int panned_top = content->y();
        results->setText(QStringLiteral("125 of 1,300 games"));
        layout->invalidate();
        QCoreApplication::processEvents();
        QCOMPARE(content->y(), panned_top);
        QVERIFY(InWindow(*search, window).bottom() < panel->geometry().top());
        QCOMPARE(panel->geometry(), keyboard_geometry);
        keyboard.Dismiss();
        QTRY_COMPARE(InWindow(*search, window).top(), original_search.top());
    }

    void controllerMovementTracksControlValuesAndSelection() {
        QSlider slider(Qt::Horizontal);
        slider.setRange(0, 1);
        const Focus::NavigationState start(&slider);
        QVERIFY(Focus::MoveInControl(slider, Qt::Key_Right, false));
        const Focus::NavigationState end(&slider);
        QVERIFY(end != start);
        QVERIFY(Focus::MoveInControl(slider, Qt::Key_Right, false));
        QVERIFY(Focus::NavigationState(&slider) == end);

        QListWidget list;
        list.addItems({QStringLiteral("First"), QStringLiteral("Second")});
        list.setCurrentRow(0);
        const Focus::NavigationState first(&list);
        list.setCurrentRow(1);
        QVERIFY(Focus::NavigationState(&list) != first);
    }

    void keyboardBoundaryFeedbackDistinguishesFocusAndPage() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        KeyboardPanel panel;
        panel.resize(900, 480);
        panel.show();
        panel.BeginSession(true);

        QVERIFY(panel.HandleControllerKey(Qt::Key_Left));
        QCOMPARE(cues, QList{Cue::CursorError});
        cues.clear();
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left, true));
        QVERIFY(panel.HandleControllerKey(Qt::Key_PageUp));
        QVERIFY(cues.isEmpty());

        cues.clear();
        QVERIFY(panel.HandleControllerKey(Qt::Key_Right));
        QCOMPARE(cues, QList{Cue::KeyFocus});
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left, true));
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left, true));
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left, true));
        QCOMPARE(cues, (QList{Cue::KeyFocus, Cue::KeyFocus, Cue::CursorError}));
        cues.clear();

        panel.SetComposition(QStringLiteral("n"), {QStringLiteral("你")});
        QVERIFY(panel.HandleControllerKey(Qt::Key_Tab));
        QVERIFY(panel.HandleControllerKey(Qt::Key_Backtab));
        QVERIFY(panel.HandleControllerKey(Qt::Key_PageDown));
        QCOMPARE(cues, (QList{Cue::CandidateFocus, Cue::CursorError, Cue::ScrollError}));
        cues.clear();
        QVERIFY(panel.HandleControllerKey(Qt::Key_PageDown, true));
        QVERIFY(cues.isEmpty());

        auto* globe = panel.findChild<QPushButton*>(QStringLiteral("keyboardGlobe"));
        QVERIFY(globe);
        globe->click();
        cues.clear();
        QVERIFY(panel.HandleControllerKey(Qt::Key_Left));
        QCOMPARE(cues, QList{Cue::CursorError});
    }

    void gameScrollPitchFollowsTheFirmwareTable() {
        namespace Feedback = Lichii::UiFeedback;
        QList<int> pitches;
        Feedback::SetPlayer([&pitches](Feedback::Playback playback) {
            QCOMPARE(playback.cue, Feedback::Cue::GameScroll);
            pitches.append(playback.semitones);
        });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        for (unsigned step = 0; step < 14; ++step) {
            Feedback::PlayGameScroll(step);
        }
        QCOMPARE(pitches, (QList{-5, 0, -3, 2, -5, -3, 0, -3, -7, -5, -3, 0, 2, -5}));
    }

    void semanticFeedbackReplacesNavigationFallback() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        {
            Feedback::ActionScope action;
            action.Fallback(Cue::Confirm);
            Feedback::Play(Cue::CandidateCommit);
        }
        {
            Feedback::ActionScope action;
            action.Fallback(Cue::Move);
        }
        QCOMPARE(cues, (QList{Cue::CandidateCommit, Cue::Move}));
    }

    void keyboardFeedbackFollowsAcceptedOperations() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QLineEdit editor;
        editor.resize(780, 500);
        editor.show();
        editor.setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Enter));
        auto* panel = editor.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        cues.clear();
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Backspace));
        QVERIFY(cues.isEmpty());
        panel->TextTyped(QStringLiteral("nihao"));
        QVERIFY(editor.text().isEmpty());
        cues.clear();
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_F10));
        QCOMPARE(cues, QList{Cue::CandidateCommit});
        QVERIFY(!editor.text().isEmpty());
        cues.clear();
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_F10));
        QCOMPARE(cues, QList{Cue::KeyboardFinish});
    }

    void pointerFeedbackPlaysOnceOnAcceptedClick() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        QDialog dialog;
        QPushButton button(QStringLiteral("Open"), &dialog);
        dialog.resize(220, 100);
        button.setGeometry(10, 10, 100, 40);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowActive(&dialog));
        QTest::mouseMove(&button, button.rect().center());
        QVERIFY(cues.isEmpty());
        QTest::mouseClick(&button, Qt::RightButton);
        QVERIFY(cues.isEmpty());
        button.setEnabled(false);
        QTest::mouseClick(&button, Qt::LeftButton);
        QVERIFY(cues.isEmpty());
        button.setEnabled(true);
        QTest::mousePress(&button, Qt::LeftButton);
        QTest::mouseRelease(&button, Qt::LeftButton, Qt::NoModifier, QPoint(140, 30));
        QVERIFY(cues.isEmpty());

        cues.clear();
        QTest::mouseClick(&button, Qt::LeftButton);
        QCOMPARE(cues, QList{Cue::Confirm});
        cues.clear();
        const auto special = connect(&button, &QPushButton::clicked, &dialog,
                                     [] { Feedback::Play(Cue::SettingsOpen); });
        QTest::mouseClick(&button, Qt::LeftButton);
        QCOMPARE(cues, QList{Cue::SettingsOpen});
        disconnect(special);

        cues.clear();
        QList<Cue> when_dialog_opens;
        connect(&button, &QPushButton::clicked, &dialog, [&] {
            QDialog nested(&dialog);
            QTimer::singleShot(0, &nested, [&] {
                when_dialog_opens = cues;
                nested.accept();
            });
            nested.exec();
        });
        QTest::mouseClick(&button, Qt::LeftButton);
        QCOMPARE(when_dialog_opens, QList{Cue::Confirm});
        QCOMPARE(cues, when_dialog_opens);
    }

    void pointerKeyboardFinishesWithTouchReleaseCue() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        KeyboardController keyboard(this, AmericanEnglish);
        QLineEdit editor;
        editor.resize(780, 500);
        editor.show();
        editor.setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        QVERIFY(keyboard.HandleControllerKey(&editor, Qt::Key_Enter));
        auto* panel = editor.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        auto* done = VisibleKey(*panel, QStringLiteral("Done"));
        QVERIFY(done);
        editor.setText(QStringLiteral("abc"));
        editor.setCursorPosition(3);
        cues.clear();
        QTest::mouseClick(&editor, Qt::LeftButton, Qt::NoModifier, QPoint(2, editor.height() / 2));
        QCoreApplication::processEvents();
        QCOMPARE(cues, QList{Cue::CursorTouch});

        cues.clear();
        QTest::mousePress(done, Qt::LeftButton);
        QVERIFY(cues.isEmpty());
        QTest::mouseRelease(done, Qt::LeftButton);
        QCOMPARE(cues, QList{Cue::KeyboardFinishUp});
        QVERIFY(!keyboard.IsOpenFor(&editor));
    }

    void pointerMenuAndRowFeedbackFollowEnabledTargets() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        QListWidget list;
        list.resize(260, 140);
        list.addItem(QStringLiteral("Selectable"));
        auto* disabled = new QListWidgetItem(QStringLiteral("Unavailable"), &list);
        disabled->setFlags(Qt::NoItemFlags);
        list.show();
        QVERIFY(QTest::qWaitForWindowActive(&list));
        QTest::mouseClick(list.viewport(), Qt::LeftButton, Qt::NoModifier,
                          list.visualItemRect(disabled).center());
        QTest::mouseClick(list.viewport(), Qt::LeftButton, Qt::NoModifier,
                          list.viewport()->rect().bottomRight() - QPoint(2, 2));
        QVERIFY(cues.isEmpty());
        QTest::mouseClick(list.viewport(), Qt::LeftButton, Qt::NoModifier,
                          list.visualItemRect(list.item(0)).center());
        QCOMPARE(cues, QList{Cue::Move});

        QMenu menu(&list);
        auto* action = menu.addAction(QStringLiteral("Action"));
        QSignalSpy activated(action, &QAction::triggered);
        menu.popup(list.mapToGlobal(QPoint(10, 10)));
        QTRY_VERIFY(menu.isVisible());
        cues.clear();
        QTest::mouseClick(&menu, Qt::LeftButton, Qt::NoModifier, menu.actionGeometry(action).center());
        QCOMPARE(activated.size(), 1);
        QCOMPARE(cues, QList{Cue::Confirm});
    }

    void topMenuClickSwitchesAndClosesWithOneCue() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });

        QMainWindow window;
        auto* bar = window.menuBar();
        auto* first = bar->addMenu(QStringLiteral("File"));
        auto* second = bar->addMenu(QStringLiteral("Tools"));
        for (auto* menu : {first, second}) {
            menu->addAction(QStringLiteral("Item"));
            connect(menu, &QMenu::aboutToShow, menu, [] { Feedback::Play(Cue::MenuOpen); });
        }
        window.resize(640, 400);
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto click = [&](QMenu* menu) {
            QTest::mouseClick(window.windowHandle(), Qt::LeftButton, Qt::NoModifier,
                              bar->mapTo(&window, bar->actionGeometry(menu->menuAction()).center()));
        };
        click(first);
        QTRY_VERIFY(first->isVisible());
        QCOMPARE(cues, QList{Cue::MenuOpen});

        cues.clear();
        click(second);
        QTRY_VERIFY(second->isVisible() && !first->isVisible());
        QCOMPARE(cues, QList{Cue::MenuOpen});

        cues.clear();
        click(second);
        QTRY_VERIFY(!second->isVisible());
        QCOMPARE(cues, QList{Cue::Back});
    }

    void pointerOutsideCancelsNativePickers() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        QWidget window;
        window.resize(420, 300);
        QComboBox combo(&window);
        combo.addItems({QStringLiteral("First"), QStringLiteral("Second")});
        window.show();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        QMenu menu(&window);
        auto* action = menu.addAction(QStringLiteral("Action"));
        QSignalSpy activated(action, &QAction::triggered);
        menu.popup(window.mapToGlobal(QPoint(40, 55)));
        QTRY_VERIFY(menu.isVisible());
        cues.clear();
        QTest::mouseClick(menu.windowHandle(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(-12, menu.height() / 2));
        QTRY_VERIFY(!menu.isVisible());
        QVERIFY(activated.isEmpty());
        QCOMPARE(cues, QList{Cue::Back});

        combo.showPopup();
        auto* popup = QApplication::activePopupWidget();
        QVERIFY(popup);
        cues.clear();
        QTest::mouseClick(popup->windowHandle(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(-12, popup->height() / 2));
        QTRY_VERIFY(!QApplication::activePopupWidget());
        QCOMPARE(combo.currentIndex(), 0);
        QCOMPARE(cues, QList{Cue::Back});

        cues.clear();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(260, 120));
        QVERIFY(cues.isEmpty());
    }

    void pointerOutsideCancelsKeyboardPickerWithoutDismissingKeyboard() {
        namespace Feedback = Lichii::UiFeedback;
        using Feedback::Cue;
        QList<Cue> cues;
        Feedback::SetPlayer([&cues](Feedback::Playback playback) { cues.append(playback.cue); });
        const auto reset = qScopeGuard([] { Feedback::SetPlayer({}); });
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QWidget window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(780, 500);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        auto* globe = panel->findChild<QPushButton*>(QStringLiteral("keyboardGlobe"));
        auto* picker = panel->findChild<QWidget*>(QStringLiteral("keyboardLanguagePicker"));
        QVERIFY(globe && picker);

        QTest::mouseClick(globe, Qt::LeftButton);
        QVERIFY(picker->isVisible());
        cues.clear();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(390, 100));
        QVERIFY(!picker->isVisible());
        QVERIFY(keyboard.IsOpenFor(&window));
        QCOMPARE(cues, QList{Cue::Back});

        auto* key = VisibleKey(*panel, QStringLiteral("l"));
        QVERIFY(key);
        QTest::mouseClick(globe, Qt::LeftButton);
        QVERIFY(picker->isVisible());
        QVERIFY(!picker->geometry().contains(key->mapTo(panel, key->rect().center())));
        cues.clear();
        QTest::mouseClick(key, Qt::LeftButton);
        QVERIFY(!picker->isVisible());
        QVERIFY(editor->text().isEmpty());
        QCOMPARE(cues, QList{Cue::Back});
    }

    void unavailableActionsFollowEditorAndPage() {
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(780, 500);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const auto press = [&](Qt::Key key) { return keyboard.HandleControllerKey(&window, key); };
        QVERIFY(press(Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        auto* shift = panel->findChild<QPushButton*>(QStringLiteral("keyboardShift"));
        auto* globe = panel->findChild<QPushButton*>(QStringLiteral("keyboardGlobe"));
        auto* done = VisibleKey(*panel, QStringLiteral("Done"));
        auto* newline = VisibleKey(*panel, QStringLiteral("New line"), true);
        const auto buttons = panel->findChildren<QPushButton*>();
        const auto delete_button = std::ranges::find_if(buttons, [](const auto* button) {
            return button->accessibleName() == QStringLiteral("Backspace (B)");
        });
        QVERIFY(shift && globe && done && newline && delete_button != buttons.end());
        auto* backspace = *delete_button;

        QVERIFY(done->isEnabled());
        QVERIFY(!newline->isEnabled());
        QVERIFY(!backspace->isEnabled());
        QSignalSpy deleted(panel, &KeyboardPanel::DeletePressed);
        QVERIFY(press(Qt::Key_Backspace));
        QVERIFY(deleted.isEmpty());

        auto* n = VisibleKey(*panel, QStringLiteral("n"));
        QVERIFY(n);
        QTest::mouseClick(n, Qt::LeftButton);
        QVERIFY(editor->text().isEmpty());
        QVERIFY(backspace->isEnabled());
        QVERIFY(press(Qt::Key_Backspace));
        QCOMPARE(deleted.size(), 1);
        QVERIFY(!backspace->isEnabled());
        editor->setText(QStringLiteral("Lichii"));
        QVERIFY(backspace->isEnabled());
        editor->setCursorPosition(0);
        QVERIFY(!backspace->isEnabled());
        editor->selectAll();
        QVERIFY(backspace->isEnabled());
        QVERIFY(press(Qt::Key_Backspace));
        QVERIFY(editor->text().isEmpty());
        QVERIFY(!backspace->isEnabled());

        editor->setValidator(new QRegularExpressionValidator(
            QRegularExpression(QStringLiteral("[A-Za-z]+")), editor));
        editor->setText(QStringLiteral("x"));
        editor->clear();
        QVERIFY(!done->isEnabled());
        QVERIFY(press(Qt::Key_F10));
        QVERIFY(keyboard.IsOpenFor(&window));

        auto* symbols = VisibleKey(*panel, QStringLiteral("符号"));
        QVERIFY(symbols && shift->isEnabled());
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(shift->property("oskCapsLocked").toBool());
        QTest::mouseClick(symbols, Qt::LeftButton);
        QVERIFY(!shift->isEnabled());
        QVERIFY(!shift->property("oskCapsLocked").toBool());
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(symbols->property("oskSelected").toBool());
        QVERIFY(symbols->property("oskFocus").toBool());
        QVERIFY(press(Qt::Key_Right));
        auto* space = VisibleKey(*panel, QStringLiteral("Space"));
        QVERIFY(space && space->property("oskFocus").toBool());
        QTest::mouseClick(globe, Qt::LeftButton);
        auto* palette_choice = VisibleKey(*panel, QStringLiteral("Symbols"));
        QVERIFY(palette_choice);
        QTest::mouseClick(palette_choice, Qt::LeftButton);
        QVERIFY(!shift->isVisible());
        QVERIFY(press(Qt::Key_Shift));
        QVERIFY(VisibleKey(*panel, QStringLiteral("¿")));
        QVERIFY(press(Qt::Key_Menu));
        QVERIFY(!keyboard.IsOpenFor(&window));

        auto* multiline = new QPlainTextEdit(&window);
        layout->insertWidget(1, multiline);
        QTRY_VERIFY(multiline->isVisible() && !panel->isVisible());
        multiline->setFocus();
        QVERIFY(press(Qt::Key_Enter));
        auto* enabled_newline = VisibleKey(*panel, QStringLiteral("New line"));
        QVERIFY(enabled_newline);
        QTest::mouseClick(enabled_newline, Qt::LeftButton);
        QCOMPARE(multiline->toPlainText(), QStringLiteral("\n"));
    }

    void oversizedCandidateStaysAvailable() {
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        editor->setMaxLength(4);
        editor->setText(QStringLiteral("123"));
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(760, 550);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());

        panel->TextTyped(QStringLiteral("nihao"));
        auto* candidate = VisibleKey(*panel, QStringLiteral("你好"));
        QVERIFY(candidate);
        QTest::mouseClick(candidate, Qt::LeftButton);
        QCOMPARE(editor->text(), QStringLiteral("123"));
        QVERIFY(candidate->isVisible());
        editor->selectAll();
        QTest::mouseClick(candidate, Qt::LeftButton);
        QCOMPARE(editor->text(), QStringLiteral("你好"));
    }

    void composingConfirmKeepsKeyboardOpen() {
        KeyboardController keyboard(this, [] { return Settings::Language::ChineseSimplified; });
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(720, 500);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());

        panel->TextTyped(QStringLiteral("woxihuanzhongwengequ"));
        auto* confirm = VisibleKey(*panel, QStringLiteral("Confirm"));
        QVERIFY(confirm);
        QVERIFY(!confirm->property("oskPrimary").toBool());
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QCOMPARE(editor->text(), QStringLiteral("我喜欢中文歌曲"));
        QVERIFY(panel->isVisible());
        QVERIFY(confirm->property("oskPrimary").toBool());
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());
    }

    void followsSystemLanguage() {
        auto system_language = Settings::Language::Chinese;
        KeyboardController keyboard(this, [&] { return system_language; });
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* text = new QLineEdit(&window);
        layout->addStretch();
        layout->addWidget(text);
        window.resize(820, 540);
        window.show();
        text->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        QVERIFY(!VisibleKey(*panel, QStringLiteral("简体")));
        QVERIFY(!VisibleKey(*panel, QStringLiteral("繁體")));
        QVERIFY(!VisibleKey(*panel, QStringLiteral("EN US")));
        const auto type_candidate = [&](const QString& keys, const QString& word,
                                        bool committed_prefix = false) {
            for (QChar key : keys) {
                auto* button = VisibleKey(*panel, QString(key));
                QVERIFY(button);
                QTest::mouseClick(button, Qt::LeftButton);
            }
            QCOMPARE(text->text(), committed_prefix ? keys : QString{});
            auto* candidate = VisibleKey(*panel, word);
            QVERIFY(candidate);
            QTest::mouseClick(candidate, Qt::LeftButton);
            QCOMPARE(text->text(), word);
        };
        type_candidate(QStringLiteral("nihao"), QStringLiteral("你好"));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());

        text->clear();
        system_language = Settings::Language::ChineseTraditional;
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        auto* zhuyin = VisibleKey(*panel, QStringLiteral("注音"));
        QVERIFY(zhuyin && zhuyin->property("oskSelected").toBool());
        type_candidate(QStringLiteral("ㄋㄧˇㄏㄠˇ"), QStringLiteral("你好"));
        text->clear();
        auto* traditional_pinyin = VisibleKey(*panel, QStringLiteral("拼音"));
        QVERIFY(traditional_pinyin);
        QTest::mouseClick(traditional_pinyin, Qt::LeftButton);
        type_candidate(QStringLiteral("xuexi"), QStringLiteral("學習"));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());

        text->clear();
        system_language = Settings::Language::EnglishBritish;
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        type_candidate(QStringLiteral("colo"), QStringLiteral("colour"), true);
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());

        text->clear();
        system_language = Settings::Language::EnglishAmerican;
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        type_candidate(QStringLiteral("colo"), QStringLiteral("color"), true);
    }

    void languagePickerAndSymbolPages() {
        KeyboardController keyboard(this, AmericanEnglish);
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* editor = new QLineEdit(&window);
        layout->addWidget(editor);
        layout->addStretch();
        window.resize(720, 500);
        window.show();
        editor->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->isVisible());

        auto* globe = panel->findChild<QPushButton*>(QStringLiteral("keyboardGlobe"));
        QVERIFY(globe && !globe->icon().pixmap(20, 20).isNull());
        QTest::mouseClick(globe, Qt::LeftButton);
        auto* picker = panel->findChild<QWidget*>(QStringLiteral("keyboardLanguagePicker"));
        QVERIFY(picker && picker->isVisible());
        const auto choices = picker->findChildren<QPushButton*>();
        QCOMPARE(choices.size(), qsizetype{5});
        QCOMPARE(choices[0]->text(), QStringLiteral("English (UK)"));
        QCOMPARE(choices[1]->text(), QStringLiteral("English (US)"));
        QCOMPARE(choices[2]->text(), QStringLiteral("简体中文"));
        QCOMPARE(choices[3]->text(), QStringLiteral("繁體中文"));
        QVERIFY(choices[1]->isChecked());
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Up));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QVERIFY(!picker->isVisible());
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Shift));
        QVERIFY(VisibleKey(*panel, QStringLiteral("£")));

        QTest::mouseClick(globe, Qt::LeftButton);
        QTest::mouseClick(choices.back(), Qt::LeftButton);
        QVERIFY(!picker->isVisible());
        QTRY_VERIFY(VisibleKey(*panel, QStringLiteral("$")));
        auto* ampersand = VisibleKey(*panel, QStringLiteral("&&"));
        QVERIFY(ampersand);
        QTest::mouseClick(ampersand, Qt::LeftButton);
        QCOMPARE(editor->text(), QStringLiteral("&"));
        auto* third_page = VisibleKey(*panel, QStringLiteral("3"));
        QVERIFY(third_page);
        QTest::mouseClick(third_page, Qt::LeftButton);
        auto* alpha = VisibleKey(*panel, QStringLiteral("α"));
        QVERIFY(alpha);
        QTest::mouseClick(alpha, Qt::LeftButton);
        QCOMPARE(editor->text(), QStringLiteral("&α"));
        QTest::mouseClick(globe, Qt::LeftButton);
        QVERIFY(choices.back()->isChecked());
        QTest::mouseClick(choices[2], Qt::LeftButton);
        QVERIFY(VisibleKey(*panel, QStringLiteral("拼音")));
        QVERIFY(!VisibleKey(*panel, QStringLiteral("α")));
        QTest::mouseClick(globe, Qt::LeftButton);
        QTest::mouseClick(choices.back(), Qt::LeftButton);
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Menu));
        QTRY_VERIFY(!panel->isVisible());
    }

    void localizedNumber() {
        KeyboardController keyboard(this, AmericanEnglish);
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* value = new QDoubleSpinBox(&window);
        value->setLocale(QLocale(QLocale::German, QLocale::Germany));
        value->setRange(-10, 10);
        value->setValue(0);
        layout->addWidget(value);
        layout->addStretch(1);
        window.resize(640, 500);
        window.show();
        value->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        QVERIFY(VisibleKey(*panel, QStringLiteral(",")));
        value->selectAll();
        panel->TextTyped(QStringLiteral("-1,5"));
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_F10));
        QTRY_VERIFY(!panel->isVisible());
        QCOMPARE(value->value(), -1.5);
    }

    void switchChineseInputModes_data() {
        QTest::addColumn<int>("width");
        QTest::newRow("narrow") << 320;
        QTest::newRow("standard") << 660;
    }

    void switchChineseInputModes() {
        QFETCH(int, width);
        auto system_language = Settings::Language::ChineseSimplified;
        KeyboardController keyboard(this, [&] { return system_language; });
        QDialog window;
        auto* layout = new QVBoxLayout(&window);
        auto* text = new QLineEdit(&window);
        layout->addStretch();
        layout->addWidget(text);
        window.resize(width, 540);
        window.show();
        text->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        auto* panel = window.findChild<KeyboardPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        auto* pinyin = VisibleKey(*panel, QStringLiteral("拼音"));
        auto* english = VisibleKey(*panel, QStringLiteral("英文"));
        auto* wubi = VisibleKey(*panel, QStringLiteral("五笔"));
        QVERIFY(pinyin && english && wubi);
        QVERIFY(pinyin->property("oskSelected").toBool());
        QVERIFY(wubi->fontMetrics().horizontalAdvance(wubi->text()) < wubi->width());
        QCOMPARE(panel->width(), window.width());
        const auto editor_geometry = InWindow(*text, window);
        QVERIFY(editor_geometry.bottom() < panel->geometry().top());

        QTest::mouseClick(english, Qt::LeftButton);
        QVERIFY(english->property("oskSelected").toBool());
        QCOMPARE(QApplication::focusWidget(), text);

        const auto type_keys = [&](const QString& keys) {
            for (QChar key : keys) {
                auto* button = VisibleKey(*panel, QString(key));
                QVERIFY(button);
                QTest::mouseClick(button, Qt::LeftButton);
            }
        };
        type_keys(QStringLiteral("nihao"));
        QCOMPARE(text->text(), QStringLiteral("nihao"));
        QVERIFY(!VisibleKey(*panel, QStringLiteral("你好")));

        QTest::mouseClick(wubi, Qt::LeftButton);
        QVERIFY(wubi->property("oskSelected").toBool());
        text->clear();
        type_keys(QStringLiteral("tsgc"));
        QCOMPARE(text->text(), QString{});
        auto* candidate = VisibleKey(*panel, QStringLiteral("我想玩游戏"));
        QVERIFY(candidate);
        QTest::mouseClick(candidate, Qt::LeftButton);
        QCOMPARE(text->text(), QStringLiteral("我想玩游戏"));

        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Menu));
        QTRY_VERIFY(!panel->isVisible());
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        QVERIFY(wubi->property("oskSelected").toBool());
        QTest::mouseClick(pinyin, Qt::LeftButton);
        QVERIFY(pinyin->property("oskSelected").toBool());

        text->clear();
        type_keys(QStringLiteral("woxiangwanyouxi"));
        QCOMPARE(text->text(), QString{});
        QTest::mouseClick(english, Qt::LeftButton);
        QCOMPARE(text->text(), QStringLiteral("我想玩游戏"));

        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Menu));
        QTRY_VERIFY(!panel->isVisible());
        system_language = Settings::Language::ChineseTraditional;
        QVERIFY(keyboard.HandleControllerKey(&window, Qt::Key_Enter));
        QTRY_VERIFY(panel->geometry().bottom() == window.height() - 1);
        auto* zhuyin = VisibleKey(*panel, QStringLiteral("注音"));
        QVERIFY(zhuyin && zhuyin->property("oskSelected").toBool());
        auto* traditional_wubi = VisibleKey(*panel, QStringLiteral("五筆"));
        QVERIFY(traditional_wubi);
        QTest::mouseClick(traditional_wubi, Qt::LeftButton);
        QVERIFY(traditional_wubi->property("oskSelected").toBool());
        text->clear();
        type_keys(QStringLiteral("tsgh"));
        candidate = VisibleKey(*panel, QStringLiteral("我想玩遊戲"));
        QVERIFY(candidate);
        QTest::mouseClick(candidate, Qt::LeftButton);
        QCOMPARE(text->text(), QStringLiteral("我想玩遊戲"));
    }
};

int main(int argc, char* argv[]) {
    Lichii::UiFeedback::PointerFeedbackApplication app(argc, argv);
    KeyboardTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "keyboard.moc"
