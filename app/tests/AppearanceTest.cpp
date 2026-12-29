// SPDX-License-Identifier: GPL-3.0-or-later
#include "MainWindow.h"
#include "UiLanguage.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstdio>

using Scheme = Qt::ColorScheme;

class AppearanceTest : public QObject {
    Q_OBJECT

    static double luminance(const QColor &color) {
        auto linear = [](double c) {
            return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
               + 0.0722 * linear(color.blueF());
    }

    static void contrast(const QColor &fg, const QColor &bg, double minimum = 4.5) {
        QVERIFY(fg.isValid() && bg.isValid());
        const double a = luminance(fg), b = luminance(bg);
        const double ratio = (qMax(a, b) + 0.05) / (qMin(a, b) + 0.05);
        QVERIFY2(ratio >= minimum, qPrintable(QString("%1 on %2: %3").arg(fg.name(), bg.name()).arg(ratio)));
    }

    static void select(QComboBox *combo, const QString &key) {
        const int index = combo->findData(key);
        QVERIFY(index >= 0);
        combo->setCurrentIndex(index);
        QApplication::processEvents();
        QCOMPARE(combo->currentData().toString(), key);
    }

    static void systemChanged(Scheme scheme) {
        // Exercise the signal connection without changing the desktop of the test runner.
        QVERIFY(QMetaObject::invokeMethod(qApp->styleHints(), "colorSchemeChanged",
                                          Qt::DirectConnection, Q_ARG(Qt::ColorScheme, scheme)));
        QApplication::processEvents();
    }

    static void checkDot(MainWindow &w, Theme::Tone tone) {
        const QImage image = w.m_statusDot->grab().toImage();
        const QColor color = image.pixelColor(image.width() / 2, image.height() / 2);
        QCOMPARE(color, Theme::colors(w.m_scheme).indicator(tone));
    }

private slots:
    void palettes() {
        for (auto scheme : {Scheme::Light, Scheme::Dark}) {
            const auto &c = Theme::colors(scheme);
            contrast(c.text, c.window);
            contrast(c.text, c.panel);
            contrast(c.text, c.hover);
            contrast(c.muted, c.window);
            contrast(c.muted, c.disabled);
            contrast(c.onAccent, c.accent);
            contrast(c.onAccent, c.accentHover);
            contrast(c.logText, c.logBackground);
            contrast(c.border, c.window, 3);
            contrast(c.border, c.panel, 3);
            contrast(c.focus, c.window, 3);
            for (const QColor &dot : {c.idle, c.busy, c.good, c.bad})
                contrast(dot, c.window);
        }
    }

    void defaultsAndSystem() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        UiLanguage language(settings);
        {
            MainWindow fresh(dir.path(), settings, language);
            QCOMPARE(fresh.m_themeCombo->currentData().toString(), QStringLiteral("auto"));
            systemChanged(Scheme::Dark);
            QCOMPARE(fresh.m_scheme, Scheme::Dark);
            systemChanged(Scheme::Light);
            QCOMPARE(fresh.m_scheme, Scheme::Light);
            systemChanged(Scheme::Dark);
            systemChanged(Scheme::Unknown);
            QCOMPARE(fresh.m_scheme, Scheme::Light);
            fresh.close();
        }
        QCOMPARE(Theme::preference(settings), QStringLiteral("auto"));
        settings.remove("ui/theme"); // upgrading an existing 1.3 profile
        MainWindow legacy(dir.path(), settings, language);
        QCOMPARE(legacy.m_scheme, Scheme::Dark);
        QCOMPARE(legacy.m_themeCombo->currentData().toString(), QStringLiteral("dark"));
        systemChanged(Scheme::Light);
        QCOMPARE(legacy.m_scheme, Scheme::Dark);
        select(legacy.m_themeCombo, "auto");
        QCOMPARE(legacy.m_scheme, Theme::resolve("auto", qApp->styleHints()->colorScheme()));
        QCOMPARE(settings.value("ui/theme").toString(), QStringLiteral("auto"));
        settings.setValue("ui/theme", "invalid");
        QCOMPARE(Theme::preference(settings), QStringLiteral("auto"));
    }

    void matrix_data() {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("theme");
        QTest::addColumn<QString>("label");
        QTest::addColumn<QString>("choice");
        QTest::addColumn<QString>("start");
        auto add = [](QString language, QString label, QString light, QString dark, QString start) {
            QTest::newRow(qPrintable(language + "-light")) << language << QString("light") << label << light << start;
            QTest::newRow(qPrintable(language + "-dark")) << language << QString("dark") << label << dark << start;
        };
        add("th-TH", "ธีม", "สว่าง", "มืด", "เริ่มรับสัญญาณ");
        add("en-US", "Theme", "Light", "Dark", "Start");
        add("zh-CN", "主题", "浅色", "深色", "开始接收");
    }

    void matrix() {
        QFETCH(QString, language);
        QFETCH(QString, theme);
        QFETCH(QString, label);
        QFETCH(QString, choice);
        QFETCH(QString, start);
        const auto expected = theme == "dark" ? Scheme::Dark : Scheme::Light;
        const auto other = theme == "dark" ? Scheme::Light : Scheme::Dark;
        const auto &colors = Theme::colors(expected);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("settings.ini");
        {
            QSettings settings(path, QSettings::IniFormat);
            UiLanguage translator(settings);
            MainWindow w(dir.path(), settings, translator);
            w.resize(580, 720);
            w.show();
            select(w.m_themeCombo, theme);
            select(w.m_languageCombo, language);
            systemChanged(other);
            QCOMPARE(w.m_scheme, expected);
            QCOMPARE(w.m_themeLabel->text(), label);
            QCOMPARE(w.m_themeCombo->currentText(), choice);
            QVERIFY(!w.styleSheet().contains('@'));
            QCOMPARE(w.m_startBtn->text(), start);
            QCOMPARE(w.centralWidget()->grab().toImage().pixelColor(2, 2), colors.window);
            QVERIFY(w.m_themeCombo->width() >= w.m_themeCombo->sizeHint().width());
            QVERIFY(w.m_nameHint->text().contains("ASCII"));
            w.m_nameEdit->setText("Studio-2");
            w.m_pinCheck->setChecked(true);
            checkDot(w, Theme::Tone::Idle);
            const auto args = w.engineArguments();
            w.m_startBtn->click();
            QCOMPARE(w.m_proc->arguments(), args);
            QCOMPARE(settings.value("name").toString(), QStringLiteral("Studio-2"));
            QVERIFY(settings.value("requirePin").toBool());
            w.m_log->clear(); // keep local key paths out of screenshots
            QTRY_VERIFY(w.m_pinLabel->isVisible());
            const auto pid = w.m_proc->processId();
            QVERIFY(pid > 0);
            QVERIFY(!w.m_startBtn->isEnabled() && w.m_stopBtn->isEnabled());
            QVERIFY(w.m_themeCombo->isEnabled() && w.m_languageCombo->isEnabled());
            const QString log = w.m_log->toPlainText();
            const QString prompt = w.m_statusText->text();
            const QString pin = w.m_pinLabel->text();
            QVERIFY(pin.contains("0 1 2 3"));
            checkDot(w, Theme::Tone::Busy);
            select(w.m_themeCombo, "auto");
            systemChanged(other);
            QCOMPARE(w.m_scheme, other);
            checkDot(w, Theme::Tone::Busy);
            select(w.m_themeCombo, theme);
            QCOMPARE(w.m_proc->processId(), pid);
            QCOMPARE(w.m_log->toPlainText(), log);
            QCOMPARE(w.m_statusText->text(), prompt);
            QCOMPARE(w.m_pinLabel->text(), pin);
            QCOMPARE(w.engineArguments(), args);
            QTRY_VERIFY(w.m_pinLabel->height() >= w.m_pinLabel->sizeHint().height());
            QVERIFY(w.m_log->height() >= w.m_log->minimumHeight());
            QCOMPARE(w.m_pinLabel->palette().color(QPalette::WindowText), colors.text);
            QCOMPARE(w.m_log->palette().color(QPalette::Text), colors.logText);
            QCOMPARE(w.m_nameHint->palette().color(QPalette::WindowText), colors.muted);
            const QString screenshots = qEnvironmentVariable("KAGAMI_TEST_SCREENSHOTS");
            if (!screenshots.isEmpty()) {
                const QString file = QDir(screenshots).filePath(language + "-" + theme + ".png");
                QVERIFY(w.grab().save(file));
            }

            // Low logical height on high-DPI displays, with the PIN still visible.
            const QSize original = w.size();
            w.resize(580, 510);
            QTRY_COMPARE(w.height(), 510);
            auto *scroll = w.m_scroll;
            QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            QTRY_VERIFY(w.m_log->mapTo(scroll->viewport(), w.m_log->rect().bottomLeft()).y()
                        < scroll->viewport()->height());
            w.resize(original);
            w.m_proc->write("s\n");
            QTRY_VERIFY(w.m_pinLabel->isHidden());
            QVERIFY(w.m_statusText->text().contains("Studio Phone"));
            checkDot(w, Theme::Tone::Good);
            select(w.m_themeCombo, theme == "dark" ? "light" : "dark");
            select(w.m_languageCombo, language == "en-US" ? "zh-CN" : "en-US");
            checkDot(w, Theme::Tone::Good);
            QCOMPARE(w.m_proc->processId(), pid);
            select(w.m_languageCombo, language);
            select(w.m_themeCombo, theme);
            QCOMPARE(w.m_proc->processId(), pid);
            QVERIFY(w.m_statusText->text().contains("Studio Phone"));
            w.m_proc->closeWriteChannel();
            QTRY_COMPARE(w.m_proc->state(), QProcess::NotRunning);
            QTRY_VERIFY(w.m_statusText->text().contains("dnssd.dll"));
            checkDot(w, Theme::Tone::Bad);
            const QString message = w.m_statusText->text();
            select(w.m_themeCombo, theme == "dark" ? "light" : "dark");
            checkDot(w, Theme::Tone::Bad);
            QCOMPARE(w.m_statusText->text(), message);
            select(w.m_themeCombo, theme);
            QVERIFY(w.m_startBtn->isEnabled());
            QCOMPARE(settings.value("ui/theme").toString(), theme);
            // Retry after a receiver failure from the bottom of a small window.
            w.resize(580, 410);
            QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            w.m_startBtn->click();
            QTRY_VERIFY(w.m_pinLabel->isVisible());
            QCOMPARE(scroll->verticalScrollBar()->value(), 0);
            w.m_stopBtn->click();
            QTRY_COMPARE(w.m_proc->state(), QProcess::NotRunning);
            QTRY_VERIFY(w.m_pinLabel->isHidden());
            QVERIFY(w.m_startBtn->isEnabled());
            checkDot(w, Theme::Tone::Idle);
            w.close();
        }
        QSettings restored(path, QSettings::IniFormat);
        UiLanguage translator(restored);
        MainWindow reopened(dir.path(), restored, translator);
        QCOMPARE(reopened.m_scheme, expected);
        QCOMPARE(reopened.m_language.choice(), language);
        QCOMPARE(reopened.m_themeCombo->currentText(), choice);
        QCOMPARE(reopened.serverName(), QStringLiteral("Studio-2"));
        QVERIFY(reopened.m_pinCheck->isChecked());
    }
};

int main(int argc, char **argv) {
    if (qEnvironmentVariableIsSet("KAGAMI_TEST_RECEIVER")) {
        QCoreApplication child(argc, argv);
        const QStringList args = child.arguments().mid(1);
        if (args.mid(0, 3) != QStringList{"-n", "Studio-2", "-nh"} || !args.contains("-pin"))
            return 2;
        std::puts("Initialized server socket\nCLIENT MUST NOW ENTER PIN = \"0123\"");
        std::fflush(stdout);
        char command[16];
        while (std::fgets(command, sizeof(command), stdin)) {
            std::puts("connection request from Studio Phone (iPhone)\n"
                      "Begin streaming to GStreamer video pipeline");
            std::fflush(stdout);
        }
        std::puts("Could not initialize dnssd library");
        return 0;
    }
    QApplication app(argc, argv);
    // Start the same binary in receiver mode through the production launch path.
    if (!qputenv("UXPLAY_EXE", app.applicationFilePath().toLocal8Bit()) ||
        !qputenv("KAGAMI_TEST_RECEIVER", "1"))
        return 1;
    AppearanceTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "AppearanceTest.moc"
