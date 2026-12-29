// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QString>

class QSettings;
class QWidget;

namespace Theme {
enum class Tone { Idle, Busy, Good, Bad };

struct Colors {
    QColor window, panel, text, muted, border;
    QColor accent, accentHover, onAccent, focus;
    QColor hover, disabled, logBackground, logText;
    QColor idle, busy, good, bad;

    QColor indicator(Tone tone) const;
};

QString preference(const QSettings &settings);
Qt::ColorScheme resolve(const QString &preference, Qt::ColorScheme system);
const Colors &colors(Qt::ColorScheme scheme);
void apply(QWidget *window, Qt::ColorScheme scheme);
} // namespace Theme
