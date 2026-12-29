// SPDX-License-Identifier: GPL-3.0-or-later
#include "Theme.h"

#include <QPalette>
#include <QSettings>
#include <QWidget>

namespace Theme {
QString preference(const QSettings &settings) {
    // A 1.3 install has receiver settings but no theme. Preserve its dark UI.
    if (!settings.contains("ui/theme") && (settings.contains("name") || settings.contains("preset")))
        return QStringLiteral("dark");
    const QString value = settings.value("ui/theme").toString();
    if (value == "light" || value == "dark")
        return value;
    return QStringLiteral("auto");
}

Qt::ColorScheme resolve(const QString &preference, Qt::ColorScheme system) {
    if (preference == "dark" || (preference == "auto" && system == Qt::ColorScheme::Dark))
        return Qt::ColorScheme::Dark;
    return Qt::ColorScheme::Light; // includes Unknown
}

const Colors &colors(Qt::ColorScheme scheme) {
    static const Colors dark = {
        // window, panel, text, muted, border
        "#1e1f26", "#2a2b34", "#f4f4f6", "#b5b6c3", "#737686",
        // accent, accentHover, onAccent, focus
        "#285fd4", "#3168df", "#ffffff", "#8fb6ff",
        // hover, disabled, logBackground, logText
        "#343541", "#33343d", "#16171c", "#a1cba6",
        // idle, busy, good, bad
        "#a9acb9", "#e0a44a", "#5cc56b", "#ff7986"
    };
    static const Colors light = {
        "#f5f7fb", "#ffffff", "#192238", "#46546a", "#788497",
        "#2054bc", "#19459e", "#ffffff", "#19459e",
        "#e6edfa", "#e1e6f0", "#eef3f8", "#185335",
        "#56637a", "#895000", "#146838", "#b12239"
    };
    return scheme == Qt::ColorScheme::Dark ? dark : light;
}

QColor Colors::indicator(Tone tone) const {
    switch (tone) {
    case Tone::Idle: return idle;
    case Tone::Busy: return busy;
    case Tone::Good: return good;
    case Tone::Bad:  return bad;
    }
    return idle;
}

void apply(QWidget *window, Qt::ColorScheme scheme) {
    const auto &c = colors(scheme);
    // Palette covers Qt-drawn details such as check marks and combo arrows.
    QPalette p;
    p.setColor(QPalette::Window, c.window);
    p.setColor(QPalette::WindowText, c.text);
    p.setColor(QPalette::Base, c.panel);
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::Button, c.panel);
    p.setColor(QPalette::ButtonText, c.text);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, c.onAccent);
    p.setColor(QPalette::Mid, c.border);
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, c.muted);
    window->setPalette(p);

    QString css = QStringLiteral(R"(
        QWidget#panel { background: @window; }
        QLabel, QCheckBox { color: @text; font-size: 13px; }
        QLabel#title { font-size: 20px; font-weight: 600; }
        QLabel[role="field"] { color: @muted; font-size: 12px; }
        QLabel[role="hint"] { color: @muted; font-size: 12px; }
        QFrame#divider { background: @border; border: none; }
        QLabel#pin {
            color: @text; background: @panel; border: 1px solid @focus;
            border-radius: 8px; font-size: 30px; font-weight: 700; padding: 9px;
        }
        QLineEdit, QComboBox, QPushButton {
            background: @panel; color: @text; border: 1px solid @border;
            border-radius: 6px; padding: 7px;
        }
        QComboBox[compact="true"] { padding: 5px; }
        QComboBox QAbstractItemView {
            background: @panel; color: @text; border: 1px solid @border;
            selection-background-color: @accent; selection-color: @onAccent;
        }
        QPushButton { padding: 10px; font-size: 14px; border-radius: 8px; }
        QPushButton:hover, QComboBox:hover { background: @hover; }
        QPushButton#start {
            background: @accent; color: @onAccent; font-weight: 600; border-color: @accent;
        }
        QPushButton#start:hover { background: @accentHover; }
        QPushButton:disabled, QPushButton#start:disabled, QComboBox:disabled, QLineEdit:disabled {
            color: @muted; background: @disabled; border-color: @border;
        }
        QCheckBox:disabled { color: @muted; }
        QPlainTextEdit {
            background: @logBackground; color: @logText; border: 1px solid @border;
            border-radius: 6px; font-family: Consolas, monospace; font-size: 12px; padding: 6px;
        }
        QLineEdit:focus, QComboBox:focus, QPushButton:focus, QPushButton#start:focus,
        QPlainTextEdit:focus { border-color: @focus; }
    )");
    // Replace the longer names first (e.g. @accentHover before @accent).
    css.replace("@accentHover", c.accentHover.name()).replace("@accent", c.accent.name())
       .replace("@onAccent", c.onAccent.name()).replace("@focus", c.focus.name())
       .replace("@window", c.window.name()).replace("@panel", c.panel.name())
       .replace("@text", c.text.name()).replace("@muted", c.muted.name())
       .replace("@hover", c.hover.name()).replace("@disabled", c.disabled.name())
       .replace("@border", c.border.name()).replace("@logBackground", c.logBackground.name())
       .replace("@logText", c.logText.name());
    window->setStyleSheet(css);
}
} // namespace Theme
