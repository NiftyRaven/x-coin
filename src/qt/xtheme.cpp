// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "xtheme.h"

#include <QFile>
#include <QPalette>
#include <QSettings>
#include <QWidget>

#include <vector>

namespace {

struct XTheme {
    const char* id;
    const char* label;
    unsigned window;
    unsigned windowText;
    unsigned base;
    unsigned altBase;
    unsigned button;
    unsigned text;
    unsigned disabledColor;
    unsigned tooltipBase;
    unsigned tooltipText;
    unsigned link;
    unsigned highlight;
    unsigned highlightedText;
    unsigned disabledHighlight;
    const char* bg;
    const char* panel;
    const char* alt;
    const char* textCss;
    const char* textOn;
    const char* ink;
    const char* muted;
    const char* hint;
    const char* status;
    const char* disabledCss;
    const char* tabMuted;
    const char* cardText;
    const char* border;
    const char* borderSoft;
    const char* cardBorder;
    const char* borderMid;
    const char* ghostBorder;
    const char* strong;
    const char* fill;
    const char* hoverFill;
    const char* pressed;
    const char* disabledFill;
    const char* error;
    const char* navHover;
    const char* page;
    const char* overviewCard;
    const char* overviewBorder;
    const char* field;
    const char* fieldFocus;
    const char* handle;
    const char* btnBg;
    const char* btnFg;
    const char* btnHover;
    const char* assetCard;
    const char* assetBorder;
    const char* negative;
    const char* pending;
    const char* txLine;
};

struct CssField {
    const char* name;
    const char* XTheme::* member;
};

const CssField kCss[] = {
    {"bg", &XTheme::bg},
    {"panel", &XTheme::panel},
    {"alt", &XTheme::alt},
    {"text", &XTheme::textCss},
    {"textOn", &XTheme::textOn},
    {"ink", &XTheme::ink},
    {"muted", &XTheme::muted},
    {"hint", &XTheme::hint},
    {"status", &XTheme::status},
    {"disabled", &XTheme::disabledCss},
    {"tabMuted", &XTheme::tabMuted},
    {"cardText", &XTheme::cardText},
    {"border", &XTheme::border},
    {"borderSoft", &XTheme::borderSoft},
    {"cardBorder", &XTheme::cardBorder},
    {"borderMid", &XTheme::borderMid},
    {"ghostBorder", &XTheme::ghostBorder},
    {"strong", &XTheme::strong},
    {"fill", &XTheme::fill},
    {"hoverFill", &XTheme::hoverFill},
    {"pressed", &XTheme::pressed},
    {"disabledFill", &XTheme::disabledFill},
    {"error", &XTheme::error},
    {"navHover", &XTheme::navHover},
    {"page", &XTheme::page},
    {"overviewCard", &XTheme::overviewCard},
    {"overviewBorder", &XTheme::overviewBorder},
    {"field", &XTheme::field},
    {"fieldFocus", &XTheme::fieldFocus},
    {"handle", &XTheme::handle},
    {"btnBg", &XTheme::btnBg},
    {"btnFg", &XTheme::btnFg},
    {"btnHover", &XTheme::btnHover},
    {"assetCard", &XTheme::assetCard},
    {"assetBorder", &XTheme::assetBorder},
    {"negative", &XTheme::negative},
    {"pending", &XTheme::pending},
    {"txLine", &XTheme::txLine},
};

XTheme ThemeDefault()
{
    XTheme t = {};
    t.id = "default";
    t.label = "Default";
    t.window = 0x000000;
    t.windowText = 0xFFFFFF;
    t.base = 0x0A0A0A;
    t.altBase = 0x161616;
    t.button = 0x121212;
    t.text = 0xFFFFFF;
    t.disabledColor = 0x787878;
    t.tooltipBase = 0x000000;
    t.tooltipText = 0xFFFFFF;
    t.link = 0xFFFFFF;
    t.highlight = 0xFFFFFF;
    t.highlightedText = 0x000000;
    t.disabledHighlight = 0x3C3C3C;
    t.bg = "#000000";
    t.panel = "#0a0a0a";
    t.alt = "#111111";
    t.textCss = "#ffffff";
    t.textOn = "#000000";
    t.ink = "#fafafa";
    t.muted = "#a1a1aa";
    t.hint = "#71717a";
    t.status = "#b0b0b0";
    t.disabledCss = "#666666";
    t.tabMuted = "#8a8a8a";
    t.cardText = "#e4e4e7";
    t.border = "#555555";
    t.borderSoft = "#333333";
    t.cardBorder = "#27272a";
    t.borderMid = "#3f3f46";
    t.ghostBorder = "#52525b";
    t.strong = "#ffffff";
    t.fill = "#ffffff";
    t.hoverFill = "#e4e4e7";
    t.pressed = "#d0d0d0";
    t.disabledFill = "#27272a";
    t.error = "#fca5a5";
    t.navHover = "#111111";
    t.page = "#000000";
    t.overviewCard = "#111111";
    t.overviewBorder = "#2a2a2a";
    t.field = "#0a0a0a";
    t.fieldFocus = "#a1a1aa";
    t.handle = "#3f3f46";
    t.btnBg = "#fafafa";
    t.btnFg = "#18181b";
    t.btnHover = "#a1a1aa";
    t.assetCard = "#161616";
    t.assetBorder = "#2e2e2e";
    t.negative = "#f87171";
    t.pending = "#d4d4d8";
    t.txLine = "#27272a";
    return t;
}

XTheme ThemeNifty()
{
    XTheme t = {};
    t.id = "nifty";
    t.label = "Nifty Theme";
    t.window = 0x020202;
    t.windowText = 0xFFFFFF;
    t.base = 0x1C2023;
    t.altBase = 0x252B2F;
    t.button = 0x1C2023;
    t.text = 0xFFFFFF;
    t.disabledColor = 0x7A848A;
    t.tooltipBase = 0x1C2023;
    t.tooltipText = 0xFFFFFF;
    t.link = 0x08D4F9;
    t.highlight = 0xC70EA4;
    t.highlightedText = 0xFFFFFF;
    t.disabledHighlight = 0x5A2A48;
    t.bg = "#020202";
    t.panel = "#1C2023";
    t.alt = "#252B2F";
    t.textCss = "#ffffff";
    t.textOn = "#041208";
    t.ink = "#ffffff";
    t.muted = "#b7c0c4";
    t.hint = "#a8b3b8";
    t.status = "#b7c0c4";
    t.disabledCss = "#6d767c";
    t.tabMuted = "#9aa3a8";
    t.cardText = "#f2f5f6";
    t.border = "#3A4448";
    t.borderSoft = "#2A3136";
    t.cardBorder = "#C70EA4";
    t.borderMid = "#3A4448";
    t.ghostBorder = "#C70EA4";
    t.strong = "#C70EA4";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #83E700, stop:1 #08D4F9)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #9AF22A, stop:1 #4AE6FF)";
    t.pressed = "#5CAD00";
    t.disabledFill = "#2A3136";
    t.error = "#ff9aa2";
    t.navHover = "#161A1C";
    t.page = "#020202";
    t.overviewCard = "#1C2023";
    t.overviewBorder = "#C70EA4";
    t.field = "#14181A";
    t.fieldFocus = "#C70EA4";
    t.handle = "#08D4F9";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #83E700, stop:1 #08D4F9)";
    t.btnFg = "#041208";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #9AF22A, stop:1 #4AE6FF)";
    t.assetCard = "#1C2023";
    t.assetBorder = "#C70EA4";
    t.negative = "#ff8f9a";
    t.pending = "#9adff0";
    t.txLine = "#2A3136";
    return t;
}

XTheme ThemeRedBlack()
{
    XTheme t = {};
    t.id = "redblack";
    t.label = "Red & Black";
    t.window = 0x000000;
    t.windowText = 0xFFFFFF;
    t.base = 0x1A0C0C;
    t.altBase = 0x241010;
    t.button = 0x140808;
    t.text = 0xFFFFFF;
    t.disabledColor = 0x8A7070;
    t.tooltipBase = 0x1A0C0C;
    t.tooltipText = 0xFFFFFF;
    t.link = 0xFF4D4D;
    t.highlight = 0xE01B24;
    t.highlightedText = 0xFFFFFF;
    t.disabledHighlight = 0x5A1010;
    t.bg = "#000000";
    t.panel = "#1A0C0C";
    t.alt = "#241010";
    t.textCss = "#ffffff";
    t.textOn = "#ffffff";
    t.ink = "#ffffff";
    t.muted = "#d4d4d4";
    t.hint = "#c8c8c8";
    t.status = "#d4d4d4";
    t.disabledCss = "#8a7070";
    t.tabMuted = "#c08080";
    t.cardText = "#f4f4f5";
    t.border = "#8B0000";
    t.borderSoft = "#3A1010";
    t.cardBorder = "#5C1515";
    t.borderMid = "#6B2020";
    t.ghostBorder = "#8B0000";
    t.strong = "#E01B24";
    t.fill = "#E01B24";
    t.hoverFill = "#C41018";
    t.pressed = "#8B0000";
    t.disabledFill = "#2A1212";
    t.error = "#ffb4b4";
    t.navHover = "#2A1010";
    t.page = "#000000";
    t.overviewCard = "#1A0C0C";
    t.overviewBorder = "#E01B24";
    t.field = "#140808";
    t.fieldFocus = "#E01B24";
    t.handle = "#E01B24";
    t.btnBg = "#E01B24";
    t.btnFg = "#ffffff";
    t.btnHover = "#8B0000";
    t.assetCard = "#1A0C0C";
    t.assetBorder = "#E01B24";
    t.negative = "#ff8a8a";
    t.pending = "#e0b0b0";
    t.txLine = "#3A1010";
    return t;
}

const std::vector<XTheme>& Themes()
{
    static const std::vector<XTheme> themes{ThemeDefault(), ThemeNifty(), ThemeRedBlack()};
    return themes;
}

int g_index = 0;

const XTheme& Current()
{
    const std::vector<XTheme>& themes = Themes();
    if (g_index < 0 || g_index >= int(themes.size()))
        return themes[0];
    return themes[g_index];
}

QColor Rgb(unsigned rgb)
{
    return QColor(int((rgb >> 16) & 0xff), int((rgb >> 8) & 0xff), int(rgb & 0xff));
}

QString Substitute(const QString& in)
{
    const XTheme& t = Current();
    QString out = in;
    for (const CssField& field : kCss) {
        const QString token = QStringLiteral("@") + QLatin1String(field.name) + QLatin1Char('@');
        out.replace(token, QLatin1String(t.*(field.member)));
    }
    return out;
}

const char* kNavPages[] = {
    "home", "receive", "send", "activity",
    "create", "transfer", "manage", "swap",
    "lotteryshare", "dividends", "node", "balances",
    nullptr
};

bool NavKnown(const QString& id)
{
    for (int i = 0; kNavPages[i]; ++i) {
        if (id == QLatin1String(kNavPages[i]))
            return true;
    }
    return false;
}

} // namespace

void XThemeUse(const QString& id)
{
    const std::vector<XTheme>& themes = Themes();
    for (int i = 0; i < int(themes.size()); ++i) {
        if (id == QLatin1String(themes[i].id)) {
            g_index = i;
            return;
        }
    }
    g_index = 0;
}

QString XThemeId()
{
    return QString::fromLatin1(Current().id);
}

bool XThemeKnown(const QString& id)
{
    for (const XTheme& theme : Themes()) {
        if (id == QLatin1String(theme.id))
            return true;
    }
    return false;
}

QString XThemeLoad(QSettings& settings)
{
    const QString saved = settings.value(QStringLiteral("strTheme")).toString();
    if (XThemeKnown(saved))
        return saved;
    const bool dark = settings.value(QStringLiteral("fDarkModeEnabled"), true).toBool();
    settings.setValue(QStringLiteral("strTheme"), QStringLiteral("default"));
    if (!dark)
        settings.setValue(QStringLiteral("fDarkModeEnabled"), true);
    return QStringLiteral("default");
}

void XThemeSave(QSettings& settings, const QString& id)
{
    const QString theme = XThemeKnown(id) ? id : QStringLiteral("default");
    settings.setValue(QStringLiteral("strTheme"), theme);
    settings.setValue(QStringLiteral("fDarkModeEnabled"), true);
}

void XThemePolish(QPalette& palette)
{
    const XTheme& t = Current();
    palette.setColor(QPalette::Window, Rgb(t.window));
    palette.setColor(QPalette::WindowText, Rgb(t.windowText));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, Rgb(t.disabledColor));
    palette.setColor(QPalette::Base, Rgb(t.base));
    palette.setColor(QPalette::AlternateBase, Rgb(t.altBase));
    palette.setColor(QPalette::ToolTipBase, Rgb(t.tooltipBase));
    palette.setColor(QPalette::ToolTipText, Rgb(t.tooltipText));
    palette.setColor(QPalette::Text, Rgb(t.text));
    palette.setColor(QPalette::Disabled, QPalette::Text, Rgb(t.disabledColor));
    palette.setColor(QPalette::Dark, Rgb(t.window));
    palette.setColor(QPalette::Shadow, Rgb(t.window));
    palette.setColor(QPalette::Button, Rgb(t.button));
    palette.setColor(QPalette::ButtonText, Rgb(t.text));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, Rgb(t.disabledColor));
    palette.setColor(QPalette::BrightText, Rgb(t.windowText));
    palette.setColor(QPalette::Link, Rgb(t.link));
    palette.setColor(QPalette::Highlight, Rgb(t.highlight));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, Rgb(t.disabledHighlight));
    palette.setColor(QPalette::HighlightedText, Rgb(t.highlightedText));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, Rgb(t.disabledColor));
}

QString XThemeCss(const char* name)
{
    const XTheme& t = Current();
    for (const CssField& field : kCss) {
        if (qstrcmp(name, field.name) == 0)
            return QLatin1String(t.*(field.member));
    }
    return QString();
}

QColor XThemeColor(const char* name)
{
    return QColor(XThemeCss(name));
}

QString XAppStyleSheet()
{
    QFile file(QStringLiteral(":/darkstyle/qss"));
    if (!file.open(QFile::ReadOnly))
        return QString();
    return Substitute(QString::fromUtf8(file.readAll()));
}

QString XPageStyleSheet()
{
    QFile file(QStringLiteral(":/darkstyle/xpages"));
    if (file.open(QFile::ReadOnly))
        return Substitute(QString::fromUtf8(file.readAll()));
    return Substitute(QString::fromLatin1(
        "QWidget { background: @bg@; color: @text@; }"
        "QPushButton#xprimary { background: @fill@; color: @textOn@; border: none; padding: 10px 22px; font-weight: 700; }"
        "QLineEdit, QComboBox, QPlainTextEdit { background: @panel@; color: @text@; border: 1px solid @strong@; }"));
}

void ApplyXPageTheme(QWidget* widget)
{
    if (widget)
        widget->setStyleSheet(XPageStyleSheet());
}

QString XNavStyleSheet()
{
    return QString::fromLatin1(
        "QWidget#xnavWrap { background: %1; }"
        "QTreeWidget#xnav { background: %1; color: %2; border: none; outline: none; font-size: 13px; }"
        "QTreeWidget#xnav::item { padding: 7px 10px; color: %2; }"
        "QTreeWidget#xnav::item:hover { background: %3; color: %2; }"
        "QTreeWidget#xnav::item:selected { background: %4; color: %5; }"
        "QTreeWidget#xnav::branch { background: %1; }"
        "QLabel#xnavBrand { background: transparent; }")
        .arg(XThemeCss("bg"), XThemeCss("text"), XThemeCss("navHover"), XThemeCss("fill"), XThemeCss("textOn"));
}

QString XBrandLogoPath()
{
    if (XThemeId() == QLatin1String("nifty"))
        return QStringLiteral(":/icons/nifty_logo");
    return QStringLiteral(":/icons/xcointext");
}

QString XHeroLogoPath()
{
    if (XThemeId() == QLatin1String("nifty"))
        return QStringLiteral(":/icons/nifty_logo");
    return QStringLiteral(":/icons/xferlogo");
}

QPixmap XBrandLogoPixmap()
{
    QPixmap mark(XBrandLogoPath());
    if (XThemeId() == QLatin1String("nifty"))
        mark = mark.scaled(88, 88, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return mark;
}

QString XSavedNavPage(bool walletEnabled)
{
    if (!walletEnabled)
        return QStringLiteral("home");
    const QString saved = QSettings().value(QStringLiteral("strNavPage")).toString();
    return NavKnown(saved) ? saved : QStringLiteral("home");
}

void XRememberNavPage(const QString& id)
{
    if (!NavKnown(id))
        return;
    QSettings().setValue(QStringLiteral("strNavPage"), id);
}
