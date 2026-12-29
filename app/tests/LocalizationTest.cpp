// SPDX-License-Identifier: GPL-3.0-or-later
#include "MainWindow.h"
#include "UiLanguage.h"

#include <QApplication>
#include <cstdio>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

class LocalizationTest : public QObject {
    Q_OBJECT

    static QStringList placeholders(const QString &text) {
        static const QRegularExpression re(QStringLiteral("%L?([1-9][0-9]?|n)"));
        QStringList result;
        auto matches = re.globalMatch(text);
        while (matches.hasNext())
            result << matches.next().captured();
        result.sort();
        return result;
    }

    static void choose(MainWindow &window, const QString &tag) {
        auto *combo = window.m_languageCombo;
        const int index = combo->findData(tag);
        QVERIFY(index >= 0);
        combo->setCurrentIndex(index);
        QCoreApplication::processEvents();
        QCOMPARE(combo->currentData().toString(), tag);
    }

private slots:
    void resolution() {
        QCOMPARE(UiLanguage::resolve("system", QLocale("th_TH")), "th-TH");
        QCOMPARE(UiLanguage::resolve("system", QLocale("zh-CN")), "zh-CN");
        QCOMPARE(UiLanguage::resolve("system", QLocale("zh-Hans-SG")), "zh-CN");
        QCOMPARE(UiLanguage::resolve("system", QLocale("zh-Hant-TW")), "en-US");
        QCOMPARE(UiLanguage::resolve("system", QLocale("fr_FR")), "en-US");
        QCOMPARE(UiLanguage::resolve("system", QLocale::c()), "en-US");
        QCOMPARE(UiLanguage::resolve("../../x", QLocale("th_TH")), "th-TH");
        QCOMPARE(UiLanguage::resolve("en-US", QLocale("zh_CN")), "en-US");
        QCOMPARE(UiLanguage::resolve("th-TH", QLocale("en_US")), "th-TH");
        QCOMPARE(UiLanguage::resolve("zh-CN", QLocale("th_TH")), "zh-CN");
    }

    void catalogs_data() {
        QTest::addColumn<QString>("tag");
        QTest::newRow("English") << QStringLiteral("en-US");
        QTest::newRow("Thai") << QStringLiteral("th-TH");
        QTest::newRow("Simplified Chinese") << QStringLiteral("zh-CN");
    }

    void catalogs() {
        QFETCH(QString, tag);
        QTranslator catalog;
        const QString path = QCoreApplication::applicationDirPath()
                             + "/translations/KagamiCast_" + tag + ".qm";
        QVERIFY2(catalog.load(path), qPrintable(path));
        QCOMPARE(catalog.language(), QString(tag).replace('-', '_'));
        QFile file("messages.ts");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QXmlStreamReader xml(&file);
        QByteArray context;
        int count = 0;
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement())
                continue;
            if (xml.name() == QLatin1String("name"))
                context = xml.readElementText().toUtf8();
            else if (xml.name() == QLatin1String("source")) {
                const QString source = xml.readElementText();
                const QString translation = catalog.translate(context.constData(), source.toUtf8().constData());
                QVERIFY2(!translation.trimmed().isEmpty(), qPrintable(source));
                QCOMPARE(placeholders(translation), placeholders(source));
                if (tag == "en-US")
                    QCOMPARE(translation, source);
                ++count;
            }
        }
        QVERIFY(!xml.hasError());
        QVERIFY(count > 0);
    }

    void fallback() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("ui/language", "th-TH");
        UiLanguage language(settings, dir.path());
        MainWindow w(dir.path(), settings, language);
        QCOMPARE(w.m_startBtn->text(), QStringLiteral("Start")); // missing
        QFile broken(dir.filePath("KagamiCast_zh-CN.qm"));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("invalid");
        broken.close();
        choose(w, "zh-CN");
        QCOMPARE(w.m_statusText->text(), QStringLiteral("Stopped"));
        QCOMPARE(settings.value("ui/language").toString(), "zh-CN");
        QVERIFY(QFile::copy(QCoreApplication::applicationDirPath() + "/translations/KagamiCast_th-TH.qm",
                            dir.filePath("KagamiCast_th-TH.qm")));
        choose(w, "th-TH");
        QCOMPARE(w.m_startBtn->text(), QStringLiteral("เริ่มรับสัญญาณ"));
        QVERIFY(broken.remove());
        // A valid QM with the wrong locale must not replace the English fallback.
        QVERIFY(QFile::copy(dir.filePath("KagamiCast_th-TH.qm"), broken.fileName()));
        choose(w, "zh-CN");
        QCOMPARE(w.m_startBtn->text(), QStringLiteral("Start"));
        QCOMPARE(settings.value("ui/language").toString(), "zh-CN");
    }

    void settingsAndName() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("settings.ini");
        {
            QSettings settings(path, QSettings::IniFormat);
            settings.setValue("name", "Office.PC");
            settings.setValue("preset", 2);
            settings.setValue("requirePin", true);
            settings.setValue("obsMode", true);
            UiLanguage language(settings);
            QCOMPARE(language.choice(), "system");
            MainWindow w(dir.path(), settings, language);
            QCOMPARE(w.serverName(), "Office-PC");
            const auto args = w.engineArguments();
            QVERIFY(args.contains("-h265"));
            QVERIFY(args.contains("-pin"));
            QVERIFY(args.join(' ').contains("d3d11ipcsink"));
            for (const auto &tag : {"en-US", "th-TH", "zh-CN"}) {
                choose(w, tag);
                QCOMPARE(w.engineArguments(), args);
                QCOMPARE(w.m_presetCombo->currentIndex(), 2);
                QVERIFY(w.m_nameHint->text().contains("ASCII"));
                for (const QString &name : QStringList{"中文", "ชื่อ", "A.B", "_A", "A@", "", "A中"}) {
                    w.m_nameEdit->setText(name);
                    QVERIFY(!w.m_startBtn->isEnabled());
                }
                w.m_nameEdit->setText(QString(41, 'a'));
                QCOMPARE(w.serverName().size(), 40);
                QVERIFY(w.m_startBtn->isEnabled());
                w.m_nameEdit->setText("A1 -_()'Z");
                QVERIFY(w.m_startBtn->isEnabled());
                w.m_nameEdit->setText("Office-PC");
            }
            w.close();
        }
        QSettings saved(path, QSettings::IniFormat);
        QCOMPARE(saved.value("name").toString(), "Office-PC");
        QCOMPARE(saved.value("preset").toInt(), 2);
        UiLanguage restored(saved);
        QCOMPARE(restored.choice(), "zh-CN");
        QVERIFY(QCoreApplication::translate("Startup", "The app is already running. Check the taskbar.")
                    .contains("任务栏"));
        MainWindow w(dir.path(), saved, restored);
        QCOMPARE(w.m_startBtn->text(), QStringLiteral("开始接收"));
        choose(w, "system");
        QCOMPARE(saved.value("ui/language").toString(), "system");
    }

    void missingExecutable() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        settings.setValue("name", QStringLiteral("客厅"));
        settings.setValue("ui/language", "invalid");
        UiLanguage language(settings);
        QCOMPARE(language.choice(), "system");
        MainWindow w(dir.path(), settings, language);
        QVERIFY(w.m_nameEdit->hasAcceptableInput());
        QVERIFY(w.serverName() != QStringLiteral("客厅"));
        choose(w, "en-US");
        const QByteArray previous = qgetenv("UXPLAY_EXE");
        qputenv("UXPLAY_EXE", dir.filePath("missing.exe").toUtf8());
        w.onStart();
        if (previous.isNull())
            qunsetenv("UXPLAY_EXE");
        else
            qputenv("UXPLAY_EXE", previous);
        QVERIFY(w.m_statusText->text().contains("missing"));
        QVERIFY(w.m_log->toPlainText().contains("missing.exe"));
        choose(w, "zh-CN");
        QVERIFY(w.m_statusText->text().contains("重新安装"));
    }

    void liveSession() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        UiLanguage language(settings);
        MainWindow w(dir.path(), settings, language);
        w.show();
        choose(w, "en-US");
        w.m_nameEdit->setText("Room-1");
        w.onProcessStateChanged(QProcess::Running);
        w.handleLine("Initialized server socket");
        QVERIFY(w.m_statusText->text().contains("Room-1"));
        w.handleLine("Accepted IPv6 client on socket 7");
        w.handleLine("CLIENT MUST NOW ENTER PIN = \"0123\"");
        const QString log = w.m_log->toPlainText();
        choose(w, "zh-CN");
        QVERIFY(w.m_statusText->text().contains("输入"));
        QVERIFY(w.m_pinLabel->text().contains("0 1 2 3"));
        QVERIFY(!w.m_pinLabel->isHidden());
        QTRY_VERIFY(w.m_pinLabel->height() >= w.m_pinLabel->sizeHint().height());
        QVERIFY(!w.m_nameEdit->isEnabled());
        QCOMPARE(w.m_log->toPlainText(), log);
        w.handleLine("connection request from 手机 (iPhone)");
        QCOMPARE(w.m_statusText->text(), QStringLiteral("已连接到 手机"));
        w.handleLine("Begin streaming to GStreamer video pipeline");
        QVERIFY(w.m_pinLabel->isHidden());
        choose(w, "th-TH");
        QCOMPARE(w.m_statusText->text(), QStringLiteral("กำลังแสดงภาพจาก 手机"));
        w.handleLine("Connection closed on socket 7");
        QVERIFY(w.m_statusText->text().contains("Room-1"));
        choose(w, "en-US");
        QVERIFY(w.m_statusText->text().startsWith("Ready."));
        QCOMPARE(w.m_startBtn->text(), QStringLiteral("Start"));
    }

    void errors_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("english");
        QTest::addColumn<QString>("chinese");
        QTest::newRow("dll") << QString("Could not initialize dnssd library") << QString("missing") << QString("找不到");
        QTest::newRow("announce") << QString("No DNS-SD Server found") << QString("announce") << QString("发布");
        QTest::newRow("service") << QString("error code -65563") << QString("DNS-SD") << QString("更新");
        QTest::newRow("conflict") << QString("kDNSServiceErr_NameConflict") << QString("in use") << QString("占用");
        QTest::newRow("options") << QString("unknown option -test") << QString("Invalid") << QString("参数");
        QTest::newRow("raw") << QString("*** ERROR: xyz-123") << QString("xyz-123") << QString("xyz-123");
    }

    void errors() {
        QFETCH(QString, line);
        QFETCH(QString, english);
        QFETCH(QString, chinese);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        UiLanguage language(settings);
        MainWindow w(dir.path(), settings, language);
        choose(w, "th-TH");
        // Exercise the actual process exit path, including a final unterminated line.
        w.m_proc->start(QCoreApplication::applicationFilePath(), {"--engine-error", line});
        QTRY_VERIFY(w.m_statusText->text().contains("บันทึก"));
        const QString log = w.m_log->toPlainText();
        QVERIFY(log.contains(line));
        choose(w, "zh-CN");
        QVERIFY(w.m_statusText->text().contains(chinese));
        QVERIFY(w.m_statusText->text().contains("日志"));
        choose(w, "en-US");
        QVERIFY(w.m_statusText->text().contains(english));
        QCOMPARE(w.m_log->toPlainText(), log);
    }
};

int main(int argc, char **argv) {
    if (argc == 3 && QByteArray(argv[1]) == "--engine-error") {
        std::fputs(argv[2], stdout);
        return 0; // uxplay can exit successfully after a fatal error
    }
    QApplication app(argc, argv);
    LocalizationTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "LocalizationTest.moc"
