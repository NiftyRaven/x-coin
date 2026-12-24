// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "xtheme.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QRadialGradient>
#include <QPalette>
#include <QSettings>
#include <QStandardPaths>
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
    const char* select;
    const char* selectText;
    const char* pending;
    const char* txLine;
    const char* accent;
    const char* scroll;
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
    {"select", &XTheme::select},
    {"selectText", &XTheme::selectText},
    {"pending", &XTheme::pending},
    {"txLine", &XTheme::txLine},
    {"accent", &XTheme::accent},
    {"scroll", &XTheme::scroll},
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
    t.hint = "#a1a1aa";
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
    t.btnHover = "#e4e4e7";
    t.assetCard = "#161616";
    t.assetBorder = "#2e2e2e";
    t.negative = "#f87171";
    t.select = "#ffffff";
    t.selectText = "#000000";
    t.pending = "#d4d4d8";
    t.txLine = "#27272a";
    t.accent = "#ffffff";
    t.scroll = "#ffffff";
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
    t.highlight = 0x08D4F9;
    t.highlightedText = 0x041208;
    t.disabledHighlight = 0x0E3A42;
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
    t.cardBorder = "#08D4F9";
    t.borderMid = "#1A6A78";
    t.ghostBorder = "#08D4F9";
    t.strong = "#08D4F9";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #83E700, stop:1 #08D4F9)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #9AF22A, stop:1 #4AE6FF)";
    t.pressed = "#5CAD00";
    t.disabledFill = "#2A3136";
    t.error = "#E6B325";
    t.navHover = "#161A1C";
    t.page = "#020202";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #243236, stop:1 #1C2023)";
    t.overviewBorder = "#08D4F9";
    t.field = "#14181A";
    t.fieldFocus = "#08D4F9";
    t.handle = "#08D4F9";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #83E700, stop:1 #08D4F9)";
    t.btnFg = "#041208";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #9AF22A, stop:1 #4AE6FF)";
    t.assetCard = "#1C2023";
    t.assetBorder = "#08D4F9";
    t.negative = "#E6B325";
    t.select = "#08D4F9";
    t.selectText = "#041208";
    t.pending = "#9adff0";
    t.txLine = "#2A3136";
    t.accent = "#83E700";
    t.scroll = "#08D4F9";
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
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #E01B24, stop:1 #8B0000)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #E01B24, stop:1 #C41018)";
    t.pressed = "#8B0000";
    t.disabledFill = "#2A1212";
    t.error = "#ffb4b4";
    t.navHover = "#2A1010";
    t.page = "#000000";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #2A1212, stop:1 #1A0C0C)";
    t.overviewBorder = "#E01B24";
    t.field = "#140808";
    t.fieldFocus = "#E01B24";
    t.handle = "#E01B24";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #E01B24, stop:1 #8B0000)";
    t.btnFg = "#ffffff";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #E01B24, stop:1 #C41018)";
    t.assetCard = "#1A0C0C";
    t.assetBorder = "#E01B24";
    t.negative = "#ff8a8a";
    t.select = "#E01B24";
    t.selectText = "#ffffff";
    t.pending = "#e0b0b0";
    t.txLine = "#3A1010";
    t.accent = "#E01B24";
    t.scroll = "#E01B24";
    return t;
}

XTheme ThemeLight()
{
    XTheme t = {};
    t.id = "light";
    t.label = "Light";
    t.window = 0xF7F8FA;
    t.windowText = 0x1A1D23;
    t.base = 0xFFFFFF;
    t.altBase = 0xE8ECF1;
    t.button = 0xFFFFFF;
    t.text = 0x1A1D23;
    t.disabledColor = 0x8B93A0;
    t.tooltipBase = 0x1A1D23;
    t.tooltipText = 0xFFFFFF;
    t.link = 0x1D4ED8;
    t.highlight = 0x1D4ED8;
    t.highlightedText = 0xFFFFFF;
    t.disabledHighlight = 0xCBD5E1;
    t.bg = "#F7F8FA";
    t.panel = "#FFFFFF";
    t.alt = "#E8ECF1";
    t.textCss = "#1A1D23";
    t.textOn = "#FFFFFF";
    t.ink = "#1A1D23";
    t.muted = "#4B5565";
    t.hint = "#4B5565";
    t.status = "#4B5565";
    t.disabledCss = "#8B93A0";
    t.tabMuted = "#5C6775";
    t.cardText = "#1A1D23";
    t.border = "#C5CEDA";
    t.borderSoft = "#D5DBE3";
    t.cardBorder = "#3B82F6";
    t.borderMid = "#C5CEDA";
    t.ghostBorder = "#94A3B8";
    t.strong = "#1D4ED8";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1E3A8A, stop:1 #2563EB)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1E3A8A, stop:1 #1D4ED8)";
    t.pressed = "#1E3A8A";
    t.disabledFill = "#E8ECF1";
    t.error = "#B91C1C";
    t.navHover = "#E8ECF1";
    t.page = "#F7F8FA";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #F3F5F8)";
    t.overviewBorder = "#3B82F6";
    t.field = "#FFFFFF";
    t.fieldFocus = "#1D4ED8";
    t.handle = "#94A3B8";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1E3A8A, stop:1 #2563EB)";
    t.btnFg = "#FFFFFF";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1E3A8A, stop:1 #1D4ED8)";
    t.assetCard = "#FFFFFF";
    t.assetBorder = "#C5CEDA";
    t.negative = "#B91C1C";
    t.select = "#1D4ED8";
    t.selectText = "#ffffff";
    t.pending = "#5C6775";
    t.txLine = "#E2E8F0";
    t.accent = "#1D4ED8";
    t.scroll = "#64748B";
    return t;
}

XTheme ThemeDracula()
{
    XTheme t = {};
    t.id = "dracula";
    t.label = "Dracula";
    t.window = 0x282A36;
    t.windowText = 0xF8F8F2;
    t.base = 0x21222C;
    t.altBase = 0x44475A;
    t.button = 0x343746;
    t.text = 0xF8F8F2;
    t.disabledColor = 0x6272A4;
    t.tooltipBase = 0x44475A;
    t.tooltipText = 0xF8F8F2;
    t.link = 0x8BE9FD;
    t.highlight = 0xBD93F9;
    t.highlightedText = 0x282A36;
    t.disabledHighlight = 0x44475A;
    t.bg = "#282A36";
    t.panel = "#343746";
    t.alt = "#44475A";
    t.textCss = "#F8F8F2";
    t.textOn = "#282A36";
    t.ink = "#F8F8F2";
    t.muted = "#9AA3D6";
    t.hint = "#9AA3D6";
    t.status = "#B4B8E0";
    t.disabledCss = "#6272A4";
    t.tabMuted = "#9AA3D6";
    t.cardText = "#F8F8F2";
    t.border = "#6272A4";
    t.borderSoft = "#44475A";
    t.cardBorder = "#BD93F9";
    t.borderMid = "#6272A4";
    t.ghostBorder = "#BD93F9";
    t.strong = "#BD93F9";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #BD93F9, stop:1 #FF79C6)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #C9A6FF, stop:1 #FF92D0)";
    t.pressed = "#B08EF0";
    t.disabledFill = "#44475A";
    t.error = "#FF5555";
    t.navHover = "#44475A";
    t.page = "#282A36";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #3C3F52, stop:1 #282A36)";
    t.overviewBorder = "#BD93F9";
    t.field = "#21222C";
    t.fieldFocus = "#BD93F9";
    t.handle = "#BD93F9";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #BD93F9, stop:1 #FF79C6)";
    t.btnFg = "#282A36";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #C9A6FF, stop:1 #FF92D0)";
    t.assetCard = "#343746";
    t.assetBorder = "#BD93F9";
    t.negative = "#FFB4B4";
    t.select = "#BD93F9";
    t.selectText = "#282A36";
    t.pending = "#FFB86C";
    t.txLine = "#44475A";
    t.accent = "#BD93F9";
    t.scroll = "#BD93F9";
    return t;
}

XTheme ThemeNord()
{
    XTheme t = {};
    t.id = "nord";
    t.label = "Nord";
    t.window = 0x2E3440;
    t.windowText = 0xECEFF4;
    t.base = 0x3B4252;
    t.altBase = 0x434C5E;
    t.button = 0x3B4252;
    t.text = 0xECEFF4;
    t.disabledColor = 0x7B88A1;
    t.tooltipBase = 0x3B4252;
    t.tooltipText = 0xECEFF4;
    t.link = 0x88C0D0;
    t.highlight = 0x88C0D0;
    t.highlightedText = 0x2E3440;
    t.disabledHighlight = 0x4C566A;
    t.bg = "#2E3440";
    t.panel = "#3B4252";
    t.alt = "#434C5E";
    t.textCss = "#ECEFF4";
    t.textOn = "#2E3440";
    t.ink = "#ECEFF4";
    t.muted = "#D8DEE9";
    t.hint = "#D8DEE9";
    t.status = "#D8DEE9";
    t.disabledCss = "#7B88A1";
    t.tabMuted = "#D8DEE9";
    t.cardText = "#ECEFF4";
    t.border = "#4C566A";
    t.borderSoft = "#434C5E";
    t.cardBorder = "#88C0D0";
    t.borderMid = "#4C566A";
    t.ghostBorder = "#88C0D0";
    t.strong = "#88C0D0";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8FBCBB, stop:1 #88C0D0)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #A3D0CF, stop:1 #9FCBDB)";
    t.pressed = "#81A1C1";
    t.disabledFill = "#434C5E";
    t.error = "#BF616A";
    t.navHover = "#434C5E";
    t.page = "#2E3440";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #434C5E, stop:1 #3B4252)";
    t.overviewBorder = "#88C0D0";
    t.field = "#2E3440";
    t.fieldFocus = "#88C0D0";
    t.handle = "#88C0D0";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #8FBCBB, stop:1 #88C0D0)";
    t.btnFg = "#2E3440";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #A3D0CF, stop:1 #9FCBDB)";
    t.assetCard = "#3B4252";
    t.assetBorder = "#88C0D0";
    t.negative = "#FFB4B4";
    t.select = "#88C0D0";
    t.selectText = "#2E3440";
    t.pending = "#EBCB8B";
    t.txLine = "#4C566A";
    t.accent = "#88C0D0";
    t.scroll = "#88C0D0";
    return t;
}

XTheme ThemeSolarized()
{
    XTheme t = {};
    t.id = "solarized";
    t.label = "Solarized Dark";
    t.window = 0x002B36;
    t.windowText = 0xEEE8D5;
    t.base = 0x073642;
    t.altBase = 0x094652;
    t.button = 0x073642;
    t.text = 0xEEE8D5;
    t.disabledColor = 0x586E75;
    t.tooltipBase = 0x073642;
    t.tooltipText = 0xEEE8D5;
    t.link = 0x2AA198;
    t.highlight = 0x2AA198;
    t.highlightedText = 0x002B36;
    t.disabledHighlight = 0x094652;
    t.bg = "#002B36";
    t.panel = "#073642";
    t.alt = "#094652";
    t.textCss = "#EEE8D5";
    t.textOn = "#002B36";
    t.ink = "#EEE8D5";
    t.muted = "#93A1A1";
    t.hint = "#93A1A1";
    t.status = "#93A1A1";
    t.disabledCss = "#586E75";
    t.tabMuted = "#93A1A1";
    t.cardText = "#EEE8D5";
    t.border = "#586E75";
    t.borderSoft = "#094652";
    t.cardBorder = "#2AA198";
    t.borderMid = "#586E75";
    t.ghostBorder = "#2AA198";
    t.strong = "#2AA198";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #2AA198, stop:1 #859900)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #35C4B8, stop:1 #9BB800)";
    t.pressed = "#2AA198";
    t.disabledFill = "#094652";
    t.error = "#DC322F";
    t.navHover = "#094652";
    t.page = "#002B36";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #094652, stop:1 #073642)";
    t.overviewBorder = "#2AA198";
    t.field = "#002B36";
    t.fieldFocus = "#2AA198";
    t.handle = "#2AA198";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #2AA198, stop:1 #859900)";
    t.btnFg = "#002B36";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #35C4B8, stop:1 #9BB800)";
    t.assetCard = "#073642";
    t.assetBorder = "#2AA198";
    t.negative = "#FFB4B4";
    t.select = "#2AA198";
    t.selectText = "#002B36";
    t.pending = "#B58900";
    t.txLine = "#094652";
    t.accent = "#2AA198";
    t.scroll = "#2AA198";
    return t;
}

XTheme ThemeGruvbox()
{
    XTheme t = {};
    t.id = "gruvbox";
    t.label = "Gruvbox Dark";
    t.window = 0x282828;
    t.windowText = 0xEBDBB2;
    t.base = 0x3C3836;
    t.altBase = 0x504945;
    t.button = 0x3C3836;
    t.text = 0xEBDBB2;
    t.disabledColor = 0x7C6F64;
    t.tooltipBase = 0x3C3836;
    t.tooltipText = 0xEBDBB2;
    t.link = 0xFE8019;
    t.highlight = 0xFE8019;
    t.highlightedText = 0x282828;
    t.disabledHighlight = 0x504945;
    t.bg = "#282828";
    t.panel = "#3C3836";
    t.alt = "#504945";
    t.textCss = "#EBDBB2";
    t.textOn = "#282828";
    t.ink = "#EBDBB2";
    t.muted = "#D5C4A1";
    t.hint = "#D5C4A1";
    t.status = "#D5C4A1";
    t.disabledCss = "#7C6F64";
    t.tabMuted = "#D5C4A1";
    t.cardText = "#EBDBB2";
    t.border = "#665C54";
    t.borderSoft = "#504945";
    t.cardBorder = "#FE8019";
    t.borderMid = "#665C54";
    t.ghostBorder = "#FE8019";
    t.strong = "#FE8019";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #FE8019, stop:1 #FABD2F)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #FF9A3C, stop:1 #FFD15A)";
    t.pressed = "#F97316";
    t.disabledFill = "#504945";
    t.error = "#FB4934";
    t.navHover = "#504945";
    t.page = "#282828";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #504945, stop:1 #3C3836)";
    t.overviewBorder = "#FE8019";
    t.field = "#282828";
    t.fieldFocus = "#FABD2F";
    t.handle = "#FE8019";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #FE8019, stop:1 #FABD2F)";
    t.btnFg = "#282828";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #FF9A3C, stop:1 #FFD15A)";
    t.assetCard = "#3C3836";
    t.assetBorder = "#FE8019";
    t.negative = "#FFB4B4";
    t.select = "#FE8019";
    t.selectText = "#282828";
    t.pending = "#FABD2F";
    t.txLine = "#504945";
    t.accent = "#FE8019";
    t.scroll = "#FE8019";
    return t;
}

XTheme ThemeOcean()
{
    XTheme t = {};
    t.id = "ocean";
    t.label = "Ocean Blue";
    t.window = 0x071422;
    t.windowText = 0xF3F8FF;
    t.base = 0x0E2438;
    t.altBase = 0x16324C;
    t.button = 0x0E2438;
    t.text = 0xF3F8FF;
    t.disabledColor = 0x6E86A3;
    t.tooltipBase = 0x0E2438;
    t.tooltipText = 0xF3F8FF;
    t.link = 0x5CC8FF;
    t.highlight = 0x1565C0;
    t.highlightedText = 0xFFFFFF;
    t.disabledHighlight = 0x16324C;
    t.bg = "#071422";
    t.panel = "#0E2438";
    t.alt = "#16324C";
    t.textCss = "#F3F8FF";
    t.textOn = "#FFFFFF";
    t.ink = "#F3F8FF";
    t.muted = "#B7C9DE";
    t.hint = "#B7C9DE";
    t.status = "#B7C9DE";
    t.disabledCss = "#6E86A3";
    t.tabMuted = "#B7C9DE";
    t.cardText = "#F3F8FF";
    t.border = "#1E4E78";
    t.borderSoft = "#16324C";
    t.cardBorder = "#3D8BFF";
    t.borderMid = "#1E4E78";
    t.ghostBorder = "#3D8BFF";
    t.strong = "#3D8BFF";
    t.fill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1248A8, stop:1 #1565C0)";
    t.hoverFill = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1565C0, stop:1 #1B6FE0)";
    t.pressed = "#0D3A86";
    t.disabledFill = "#16324C";
    t.error = "#FF8A5B";
    t.navHover = "#16324C";
    t.page = "#071422";
    t.overviewCard = "qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #14324C, stop:1 #0E2438)";
    t.overviewBorder = "#3D8BFF";
    t.field = "#071422";
    t.fieldFocus = "#5CC8FF";
    t.handle = "#3D8BFF";
    t.btnBg = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1248A8, stop:1 #1565C0)";
    t.btnFg = "#FFFFFF";
    t.btnHover = "qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #1565C0, stop:1 #1B6FE0)";
    t.assetCard = "#0E2438";
    t.assetBorder = "#3D8BFF";
    t.negative = "#FF8A5B";
    t.select = "#1565C0";
    t.selectText = "#ffffff";
    t.pending = "#5CC8FF";
    t.txLine = "#16324C";
    t.accent = "#3D8BFF";
    t.scroll = "#3D8BFF";
    return t;
}

XTheme ThemeLampy()
{
    XTheme t = {};
    t.id = "lampy";
    t.label = "Lampy";
    t.window = 0x000000;
    t.windowText = 0xF4F6FA;
    t.base = 0x0A0B0E;
    t.altBase = 0x121418;
    t.button = 0x121418;
    t.text = 0xF4F6FA;
    t.disabledColor = 0x6B7280;
    t.tooltipBase = 0x0A0B0E;
    t.tooltipText = 0xF4F6FA;
    t.link = 0xE5C158;
    t.highlight = 0xE5C158;
    t.highlightedText = 0x000000;
    t.disabledHighlight = 0x3A3420;
    t.bg = "#000000";
    t.panel = "#0A0B0E";
    t.alt = "#121418";
    t.textCss = "#F4F6FA";
    t.textOn = "#000000";
    t.ink = "#F4F6FA";
    t.muted = "#9EA6B5";
    t.hint = "#9EA6B5";
    t.status = "#9EA6B5";
    t.disabledCss = "#6B7280";
    t.tabMuted = "#9EA6B5";
    t.cardText = "#F4F6FA";
    t.border = "#3A3F4A";
    t.borderSoft = "#1C1F26";
    t.cardBorder = "#E5C158";
    t.borderMid = "#3A3F4A";
    t.ghostBorder = "#E5C158";
    t.strong = "#E5C158";
    t.fill = "#E5C158";
    t.hoverFill = "#F0D27A";
    t.pressed = "#C9A63E";
    t.disabledFill = "#1C1F26";
    t.error = "#F0A0A0";
    t.navHover = "#121418";
    t.page = "#000000";
    t.overviewCard = "#0A0B0E";
    t.overviewBorder = "#E5C158";
    t.field = "#0A0B0E";
    t.fieldFocus = "#E5C158";
    t.handle = "#E5C158";
    t.btnBg = "#E5C158";
    t.btnFg = "#000000";
    t.btnHover = "#F0D27A";
    t.assetCard = "#121418";
    t.assetBorder = "#E5C158";
    t.negative = "#FFB4B4";
    t.select = "#E5C158";
    t.selectText = "#000000";
    t.pending = "#E5C158";
    t.txLine = "#1C1F26";
    t.accent = "#E5C158";
    t.scroll = "#E5C158";
    return t;
}

XTheme ThemeCorvus()
{
    XTheme t = {};
    t.id = "corvus";
    t.label = "Corvus";
    t.window = 0x050608;
    t.windowText = 0xE8D8BE;
    t.base = 0x0D1017;
    t.altBase = 0x141925;
    t.button = 0x141925;
    t.text = 0xE8D8BE;
    t.disabledColor = 0x6F6A62;
    t.tooltipBase = 0x0D1017;
    t.tooltipText = 0xE8D8BE;
    t.link = 0x9BAE98;
    t.highlight = 0x9BAE98;
    t.highlightedText = 0x050608;
    t.disabledHighlight = 0x2A3330;
    t.bg = "#050608";
    t.panel = "#0D1017";
    t.alt = "#141925";
    t.textCss = "#E8D8BE";
    t.textOn = "#050608";
    t.ink = "#E8D8BE";
    t.muted = "#9E978B";
    t.hint = "#9E978B";
    t.status = "#9E978B";
    t.disabledCss = "#6F6A62";
    t.tabMuted = "#9E978B";
    t.cardText = "#E8D8BE";
    t.border = "#3A403C";
    t.borderSoft = "#1C2230";
    t.cardBorder = "#9BAE98";
    t.borderMid = "#3A403C";
    t.ghostBorder = "#9BAE98";
    t.strong = "#9BAE98";
    t.fill = "#9BAE98";
    t.hoverFill = "#D88A72";
    t.pressed = "#7E927C";
    t.disabledFill = "#1C2230";
    t.error = "#E8A090";
    t.navHover = "#141925";
    t.page = "#050608";
    t.overviewCard = "#0D1017";
    t.overviewBorder = "#9BAE98";
    t.field = "#0D1017";
    t.fieldFocus = "#9BAE98";
    t.handle = "#9BAE98";
    t.btnBg = "#9BAE98";
    t.btnFg = "#050608";
    t.btnHover = "#D88A72";
    t.assetCard = "#141925";
    t.assetBorder = "#D88A72";
    t.negative = "#FFB4B4";
    t.select = "#9BAE98";
    t.selectText = "#050608";
    t.pending = "#B87A4B";
    t.txLine = "#1C2230";
    t.accent = "#D88A72";
    t.scroll = "#9BAE98";
    return t;
}

const std::vector<XTheme>& Themes()
{
    static const std::vector<XTheme> themes{
        ThemeDefault(), ThemeLight(), ThemeNifty(), ThemeRedBlack(),
        ThemeDracula(), ThemeNord(), ThemeSolarized(), ThemeGruvbox(), ThemeOcean(),
        ThemeLampy(), ThemeCorvus()};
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

QString StyleCacheDir()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (dir.isEmpty())
        dir = QDir::tempPath() + QStringLiteral("/xcoin-qt");
    dir += QStringLiteral("/style");
    QDir().mkpath(dir);
    return dir;
}

QString CssFileUrl(const QString& path)
{
    QString out = path;
    out.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return out;
}

QString SaveStyleImage(const QString& name, const QImage& image)
{
    static QHash<QString, QString> cached;
    const QString key = XThemeId() + QLatin1Char('-') + name;
    if (cached.contains(key) && QFile::exists(cached.value(key)))
        return CssFileUrl(cached.value(key));
    const QString path = StyleCacheDir() + QLatin1Char('/') + key + QStringLiteral(".png");
    image.save(path, "PNG");
    cached.insert(key, path);
    return CssFileUrl(path);
}

QImage PaintChevron(const QColor& color, bool down)
{
    QImage img(12, 8, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (down) {
        painter.drawLine(QPointF(1.5, 2.0), QPointF(6.0, 6.0));
        painter.drawLine(QPointF(6.0, 6.0), QPointF(10.5, 2.0));
    } else {
        painter.drawLine(QPointF(1.5, 6.0), QPointF(6.0, 2.0));
        painter.drawLine(QPointF(6.0, 2.0), QPointF(10.5, 6.0));
    }
    return img;
}

QImage PaintCheck(const QColor& border, const QColor& fill, const QColor& mark, int state)
{
    QImage img(16, 16, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0.5, 0.5, 15.0, 15.0), 4.0, 4.0);
    painter.fillPath(path, fill);
    painter.setPen(QPen(border, 1.2));
    painter.drawPath(path);
    if (state == 1) {
        painter.setPen(QPen(mark, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawLine(QPointF(3.5, 8.2), QPointF(6.6, 11.4));
        painter.drawLine(QPointF(6.6, 11.4), QPointF(12.4, 4.6));
    } else if (state == 2) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(mark);
        painter.drawRoundedRect(QRectF(4.0, 7.0, 8.0, 2.0), 1.0, 1.0);
    }
    return img;
}

// The plain QCheckBox indicator, drawn like the bundled 24x24 darkstyle
// icons: an outline when unchecked, a filled box with the tick cut out
// (the indicator background shows through) when checked. The bundled
// icons are white, so on a light background the checked box was white
// on white and no tick showed; these take the theme's colour.
QImage PaintBox(const QColor& color, bool checked)
{
    QImage img(24, 24, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter painter(&img);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (!checked) {
        painter.setPen(QPen(color, 2.0, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        painter.drawRect(QRectF(4.0, 4.0, 16.0, 16.0));
        return img;
    }
    painter.fillRect(QRectF(3.0, 3.0, 18.0, 18.0), color);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.setPen(QPen(Qt::black, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawLine(QPointF(6.5, 11.5), QPointF(9.5, 14.5));
    painter.drawLine(QPointF(9.5, 14.5), QPointF(17.0, 7.0));
    return img;
}

QString ApplyStyleImages(QString css)
{
    const QColor ink = XThemeColor("text");
    const QColor muted = XThemeColor("muted");
    const QColor disabled = XThemeColor("disabled");
    const QColor panel = XThemeColor("panel");
    const QColor fill = XThemeColor("fill");
    const QColor onFill = XThemeColor("textOn");
    const QColor strong = XThemeColor("strong");
    css.replace(QStringLiteral("@boxOff@"), SaveStyleImage(QStringLiteral("box-off"), PaintBox(strong, false)));
    css.replace(QStringLiteral("@boxOn@"), SaveStyleImage(QStringLiteral("box-on"), PaintBox(strong, true)));
    css.replace(QStringLiteral("@comboDown@"), SaveStyleImage(QStringLiteral("combo-down"), PaintChevron(ink, true)));
    css.replace(QStringLiteral("@spinUp@"), SaveStyleImage(QStringLiteral("spin-up"), PaintChevron(ink, false)));
    css.replace(QStringLiteral("@spinDown@"), SaveStyleImage(QStringLiteral("spin-down"), PaintChevron(ink, true)));
    css.replace(QStringLiteral("@treeOff@"), SaveStyleImage(QStringLiteral("tree-off"), PaintCheck(strong, panel, onFill, 0)));
    css.replace(QStringLiteral("@treeOffHover@"), SaveStyleImage(QStringLiteral("tree-off-hover"), PaintCheck(ink, panel, onFill, 0)));
    css.replace(QStringLiteral("@treeOn@"), SaveStyleImage(QStringLiteral("tree-on"), PaintCheck(strong, fill, onFill, 1)));
    css.replace(QStringLiteral("@treeOnHover@"), SaveStyleImage(QStringLiteral("tree-on-hover"), PaintCheck(ink, fill, onFill, 1)));
    css.replace(QStringLiteral("@treePartial@"), SaveStyleImage(QStringLiteral("tree-partial"), PaintCheck(strong, fill, onFill, 2)));
    css.replace(QStringLiteral("@treePartialHover@"), SaveStyleImage(QStringLiteral("tree-partial-hover"), PaintCheck(ink, fill, onFill, 2)));
    css.replace(QStringLiteral("@treeOffDisabled@"), SaveStyleImage(QStringLiteral("tree-off-disabled"), PaintCheck(disabled, panel, muted, 0)));
    css.replace(QStringLiteral("@treeOnDisabled@"), SaveStyleImage(QStringLiteral("tree-on-disabled"), PaintCheck(disabled, muted, panel, 1)));
    css.replace(QStringLiteral("@treePartialDisabled@"), SaveStyleImage(QStringLiteral("tree-partial-disabled"), PaintCheck(disabled, muted, panel, 2)));
    return css;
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

int XThemeCount()
{
    return int(Themes().size());
}

QString XThemeIdAt(int index)
{
    const std::vector<XTheme>& themes = Themes();
    if (index < 0 || index >= int(themes.size()))
        return QString::fromLatin1(themes[0].id);
    return QString::fromLatin1(themes[index].id);
}

QString XThemeLabelAt(int index)
{
    const std::vector<XTheme>& themes = Themes();
    if (index < 0 || index >= int(themes.size()))
        return QString::fromLatin1(themes[0].label);
    return QString::fromLatin1(themes[index].label);
}

QIcon XThemeSwatch(int index)
{
    const std::vector<XTheme>& themes = Themes();
    const XTheme& theme = (index < 0 || index >= int(themes.size())) ? themes[0] : themes[index];
    QPixmap pix(28, 16);
    pix.fill(Qt::transparent);
    QPainter painter(&pix);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QLinearGradient gradient(0, 0, 28, 16);
    gradient.setColorAt(0, QColor(QLatin1String(theme.accent)));
    gradient.setColorAt(1, Rgb(theme.link));
    painter.setBrush(gradient);
    painter.setPen(QPen(QColor(QLatin1String(theme.textCss)), 1));
    painter.drawRoundedRect(QRectF(0.5, 0.5, 27, 15), 4, 4);
    return QIcon(pix);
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
    const QString theme = dark ? QStringLiteral("default") : QStringLiteral("light");
    settings.setValue(QStringLiteral("strTheme"), theme);
    return theme;
}

void XThemeSave(QSettings& settings, const QString& id)
{
    const QString theme = XThemeKnown(id) ? id : QStringLiteral("default");
    settings.setValue(QStringLiteral("strTheme"), theme);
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
    const bool base = XThemeId() == QLatin1String("default");
    QFile file(base ? QStringLiteral(":/darkstyle/baseqss") : QStringLiteral(":/darkstyle/qss"));
    if (!file.open(QFile::ReadOnly))
        return QString();
    const QString raw = QString::fromUtf8(file.readAll());
    return ApplyStyleImages(Substitute(raw));
}

QString XPageStyleSheet()
{
    const bool base = XThemeId() == QLatin1String("default");
    QFile file(base ? QStringLiteral(":/darkstyle/basexpages") : QStringLiteral(":/darkstyle/xpages"));
    if (file.open(QFile::ReadOnly)) {
        const QString raw = QString::fromUtf8(file.readAll());
        return ApplyStyleImages(Substitute(raw));
    }
    return ApplyStyleImages(Substitute(QString::fromLatin1(
        "QWidget { background: @bg@; color: @text@; }"
        "QPushButton#xprimary { background: @fill@; color: @textOn@; border: none; padding: 10px 22px; font-weight: 700; }"
        "QLineEdit, QComboBox, QPlainTextEdit { background: @panel@; color: @text@; border: 1px solid @strong@; }")));
}

void ApplyXPageTheme(QWidget* widget)
{
    if (widget)
        widget->setStyleSheet(XPageStyleSheet());
}

QString XNavStyleSheet()
{
    if (XThemeId() == QLatin1String("default")) {
        return QString::fromLatin1(
            "QWidget#xnavWrap { background: #000000; }"
            "QTreeWidget#xnav { background: #000000; color: #ffffff; border: none; outline: none; font-size: 13px; }"
            "QTreeWidget#xnav::item { padding: 7px 10px; }"
            "QTreeWidget#xnav::item:hover { background: #111111; }"
            "QTreeWidget#xnav::item:selected { background: #ffffff; color: #000000; }"
            "QTreeWidget#xnav::branch { background: #000000; }"
            "QLabel#xnavBrand { background: transparent; }");
    }
    return QString::fromLatin1(
        "QWidget#xnavWrap { background: %1; }"
        "QTreeWidget#xnav { background: %1; color: %2; border: none; outline: none; font-size: 13px; }"
        "QTreeWidget#xnav::item { padding: 8px 12px; margin: 1px 6px; border-radius: 8px; color: %2; }"
        "QTreeWidget#xnav::item:hover { background: %3; color: %2; border-radius: 8px; }"
        "QTreeWidget#xnav::item:selected { background: %4; color: %5; border-radius: 8px; }"
        "QTreeWidget#xnav::branch { background: %1; }"
        "QLabel#xnavBrand { background: transparent; }")
        .arg(XThemeCss("bg"), XThemeCss("text"), XThemeCss("navHover"), XThemeCss("fill"), XThemeCss("textOn"));
}

static bool XThemeHasOwnLogo()
{
    const QString id = XThemeId();
    return id == QLatin1String("nifty") || id == QLatin1String("lampy") || id == QLatin1String("corvus");
}

QString XBrandLogoPath()
{
    if (XThemeId() == QLatin1String("nifty"))
        return QStringLiteral(":/icons/nifty_logo");
    if (XThemeId() == QLatin1String("lampy"))
        return QStringLiteral(":/icons/lampy-logo");
    if (XThemeId() == QLatin1String("corvus"))
        return QStringLiteral(":/icons/corvus-logo");
    return QStringLiteral(":/icons/xcointext");
}

QString XHeroLogoPath()
{
    if (XThemeHasOwnLogo())
        return XBrandLogoPath();
    return QStringLiteral(":/icons/xferlogo");
}

static QImage XMarkFromPlate(const QImage& source, const QColor& ink, int fadeFrom, int fadeTo)
{
    QImage img = source.convertToFormat(QImage::Format_ARGB32);
    const int span = qMax(1, fadeTo - fadeFrom);
    for (int y = 0; y < img.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb pixel = line[x];
            const int lum = (qRed(pixel) + qGreen(pixel) + qBlue(pixel)) / 3;
            const int vis = qBound(0, (lum - fadeFrom) * 255 / span, 255);
            const int alpha = vis * qAlpha(pixel) / 255;
            line[x] = qRgba(ink.red(), ink.green(), ink.blue(), alpha);
        }
    }
    return img;
}

QPixmap XBrandLogoPixmap()
{
    if (XThemeHasOwnLogo()) {
        return QPixmap(XBrandLogoPath()).scaled(88, 88, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (XThemeId() == QLatin1String("default"))
        return QPixmap(QStringLiteral(":/icons/xcointext"));
    const QImage marked = XMarkFromPlate(QImage(QStringLiteral(":/icons/xcointext")), XThemeColor("ink"), 8, 48);
    return QPixmap::fromImage(marked).scaledToWidth(200, Qt::SmoothTransformation);
}

static int XSmoothByte(int lum, int lo, int hi)
{
    if (lum <= lo)
        return 0;
    if (lum >= hi)
        return 255;
    const double t = double(lum - lo) / double(hi - lo);
    const double s = t * t * (3.0 - 2.0 * t);
    return int(s * 255.0 + 0.5);
}

/** Keep the metal's shading and glow. The dark plate becomes transparent with a smooth edge. */
static QImage XLumaMatte(const QImage& source)
{
    QImage img = source.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb pixel = line[x];
            const int lum = int(0.2126 * qRed(pixel) + 0.7152 * qGreen(pixel) + 0.0722 * qBlue(pixel) + 0.5);
            const int vis = XSmoothByte(lum, 18, 70);
            const int alpha = vis * qAlpha(pixel) / 255;
            line[x] = qRgba(qRed(pixel), qGreen(pixel), qBlue(pixel), alpha);
        }
    }
    return img;
}

static QImage XOnDarkDisc(const QImage& mark)
{
    QImage out(mark.size(), QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPointF center(mark.width() / 2.0, mark.height() / 2.0 + 6.0);
    const qreal radius = 168.0;
    QRadialGradient disc(center, radius);
    disc.setColorAt(0.0, QColor(8, 10, 14, 200));
    disc.setColorAt(0.72, QColor(8, 10, 14, 80));
    disc.setColorAt(1.0, QColor(8, 10, 14, 0));
    painter.setPen(Qt::NoPen);
    painter.setBrush(disc);
    painter.drawEllipse(center, radius, radius);
    painter.drawImage(0, 0, mark);
    return out;
}

QPixmap XHeroLogoPixmap()
{
    if (XThemeHasOwnLogo())
        return QPixmap(XHeroLogoPath());
    const QImage source(QStringLiteral(":/icons/xferlogo"));
    if (XThemeId() == QLatin1String("default"))
        return QPixmap::fromImage(source);
    const QImage matted = XLumaMatte(source);
    if (XThemeId() == QLatin1String("light"))
        return QPixmap::fromImage(XOnDarkDisc(matted));
    return QPixmap::fromImage(matted);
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

bool XConsumeNavRestore(bool& alreadyRestored, bool walletAdded)
{
    if (!walletAdded || alreadyRestored)
        return false;
    alreadyRestored = true;
    return true;
}
