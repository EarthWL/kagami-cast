// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLocale>
#include <QSettings>
#include <QTranslator>

// Owned by main, from before the first startup dialog until the window is gone.
class UiLanguage {
public:
    explicit UiLanguage(QSettings &settings, const QString &catalogDir = {});
    static QString resolve(const QString &choice, const QLocale &displayLocale);
    QString choice() const { return m_choice; }
    void select(const QString &choice);

private:
    void apply(const QString &choice);
    QSettings &m_settings;
    const QString m_catalogDir;
    QString m_choice;
    QTranslator m_translator;
};
