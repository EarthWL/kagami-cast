// SPDX-License-Identifier: GPL-3.0-or-later
#include "UiLanguage.h"

#include <QCoreApplication>
#include <QFileInfo>

namespace {
const QString kKey = QStringLiteral("ui/language");

QString normalized(const QString &choice) {
    if (choice == "en-US" || choice == "th-TH" || choice == "zh-CN")
        return choice;
    return QStringLiteral("system");
}
} // namespace

UiLanguage::UiLanguage(QSettings &settings, const QString &catalogDir)
    : m_settings(settings),
      m_catalogDir(catalogDir.isEmpty() ? QCoreApplication::applicationDirPath() + "/translations"
                                        : catalogDir) {
    apply(settings.value(kKey).toString());
}

QString UiLanguage::resolve(const QString &choice, const QLocale &displayLocale) {
    const QString tag = normalized(choice);
    if (tag != "system")
        return tag;
    if (displayLocale.language() == QLocale::Thai)
        return QStringLiteral("th-TH");
    if (displayLocale.language() == QLocale::Chinese &&
        displayLocale.script() == QLocale::SimplifiedHanScript)
        return QStringLiteral("zh-CN");
    return QStringLiteral("en-US");
}

void UiLanguage::apply(const QString &choice) {
    m_choice = normalized(choice);
    // On Windows the display language can differ from the regional format.
    const QLocale system = QLocale::system();
    const QLocale display(system.uiLanguages().value(0, system.name()));
    const QString tag = resolve(m_choice, display);
    const QString path = m_catalogDir + QStringLiteral("/KagamiCast_%1.qm").arg(tag);

    QCoreApplication::removeTranslator(&m_translator);
    // The source strings are complete English, even if a catalog is damaged.
    if (QFileInfo(path).isFile() && m_translator.load(path) &&
        m_translator.language().replace('_', '-') == tag)
        QCoreApplication::installTranslator(&m_translator);
}

void UiLanguage::select(const QString &choice) {
    apply(choice);
    m_settings.setValue(kKey, m_choice);
    m_settings.sync();
}
