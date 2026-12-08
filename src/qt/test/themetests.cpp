// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "themetests.h"

#include "xtheme.h"

#include <QColor>
#include <QImage>
#include <QCoreApplication>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

namespace {

struct SettingsGuard {
    QTemporaryDir dir;
    QSettings::Format previousFormat;
    QString previousOrg;
    QString previousApp;
    SettingsGuard()
        : previousFormat(QSettings::defaultFormat()),
          previousOrg(QCoreApplication::organizationName()),
          previousApp(QCoreApplication::applicationName())
    {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("XCoinThemeTest"));
        QCoreApplication::setApplicationName(QStringLiteral("theme-test"));
    }
    ~SettingsGuard()
    {
        QSettings::setDefaultFormat(previousFormat);
        QCoreApplication::setOrganizationName(previousOrg);
        QCoreApplication::setApplicationName(previousApp);
    }
};

struct ThemeGuard {
    QString previous;
    ThemeGuard() : previous(XThemeId()) {}
    ~ThemeGuard() { XThemeUse(previous); }
};

double Channel(int c)
{
    const double s = c / 255.0;
    return s <= 0.03928 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

double Contrast(const QColor& a, const QColor& b)
{
    const double l1 = 0.2126 * Channel(a.red()) + 0.7152 * Channel(a.green()) + 0.0722 * Channel(a.blue());
    const double l2 = 0.2126 * Channel(b.red()) + 0.7152 * Channel(b.green()) + 0.0722 * Channel(b.blue());
    const double hi = l1 > l2 ? l1 : l2;
    const double lo = l1 > l2 ? l2 : l1;
    return (hi + 0.05) / (lo + 0.05);
}

} // namespace

#define EXPECT_READABLE(fg, bg) \
    do { \
        const QColor _fg = (fg); \
        const QColor _bg = (bg); \
        QVERIFY2(_fg.isValid() && _bg.isValid(), "theme color did not parse"); \
        if (Contrast(_fg, _bg) < 4.5) \
            QFAIL(qPrintable(QStringLiteral("%1 on %2 contrast %3").arg(_fg.name(), _bg.name()).arg(Contrast(_fg, _bg)))); \
    } while (0)

void ThemeTests::persistsAndMigrates()
{
    SettingsGuard guard;
    QVERIFY(guard.dir.isValid());
    QSettings probe;
    QVERIFY(probe.fileName().startsWith(guard.dir.path()));

    probe.setValue(QStringLiteral("fDarkModeEnabled"), true);
    probe.remove(QStringLiteral("strTheme"));
    probe.sync();
    QCOMPARE(XThemeLoad(probe), QStringLiteral("default"));
    QCOMPARE(probe.value(QStringLiteral("strTheme")).toString(), QStringLiteral("default"));
    QCOMPARE(probe.value(QStringLiteral("fDarkModeEnabled")).toBool(), true);

    probe.setValue(QStringLiteral("fDarkModeEnabled"), false);
    probe.remove(QStringLiteral("strTheme"));
    probe.sync();
    QCOMPARE(XThemeLoad(probe), QStringLiteral("light"));
    QCOMPARE(probe.value(QStringLiteral("strTheme")).toString(), QStringLiteral("light"));
    QCOMPARE(probe.value(QStringLiteral("fDarkModeEnabled")).toBool(), false);

    probe.remove(QStringLiteral("fDarkModeEnabled"));
    probe.remove(QStringLiteral("strTheme"));
    probe.sync();
    QCOMPARE(XThemeLoad(probe), QStringLiteral("default"));

    probe.setValue(QStringLiteral("strTheme"), QStringLiteral("nifty"));
    probe.setValue(QStringLiteral("fDarkModeEnabled"), true);
    probe.sync();
    QCOMPARE(XThemeLoad(probe), QStringLiteral("nifty"));

    probe.setValue(QStringLiteral("strTheme"), QStringLiteral("no-such-theme"));
    probe.sync();
    QCOMPARE(XThemeLoad(probe), QStringLiteral("default"));

    probe.remove(QStringLiteral("fDarkModeEnabled"));
    XThemeSave(probe, QStringLiteral("redblack"));
    probe.sync();
    QSettings again;
    QCOMPARE(again.value(QStringLiteral("strTheme")).toString(), QStringLiteral("redblack"));
    QCOMPARE(XThemeLoad(again), QStringLiteral("redblack"));
    QVERIFY(!again.contains(QStringLiteral("fDarkModeEnabled")));

    XThemeSave(again, QStringLiteral("not-a-theme"));
    QCOMPARE(again.value(QStringLiteral("strTheme")).toString(), QStringLiteral("default"));
}

void ThemeTests::palettesAndStyles()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);

    XThemeUse(QStringLiteral("default"));
    QPalette palette;
    XThemePolish(palette);
    QCOMPARE(palette.color(QPalette::Window), QColor(0, 0, 0));
    QCOMPARE(palette.color(QPalette::WindowText), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Base), QColor(10, 10, 10));
    QCOMPARE(palette.color(QPalette::AlternateBase), QColor(22, 22, 22));
    QCOMPARE(palette.color(QPalette::Button), QColor(18, 18, 18));
    QCOMPARE(palette.color(QPalette::Text), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Highlight), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::HighlightedText), QColor(Qt::black));
    QCOMPARE(palette.color(QPalette::Link), QColor(Qt::white));
    QCOMPARE(XThemeCss("page"), QStringLiteral("#000000"));
    QCOMPARE(XThemeCss("overviewCard"), QStringLiteral("#111111"));
    QCOMPARE(XThemeCss("ink"), QStringLiteral("#fafafa"));
    QVERIFY(XThemeCss("btnBg").contains(QStringLiteral("#ffffff")));
    QCOMPARE(XThemeCss("btnFg"), QStringLiteral("#18181b"));
    QCOMPARE(XThemeCss("assetCard"), QStringLiteral("#161616"));

    const QString app = XAppStyleSheet();
    const QString pages = XPageStyleSheet();
    QVERIFY(!app.isEmpty());
    QVERIFY(!pages.isEmpty());
    QVERIFY(!app.contains(QLatin1Char('@')));
    QVERIFY(!pages.contains(QLatin1Char('@')));
    QVERIFY(app.contains(QStringLiteral("#000000")));
    QVERIFY(app.contains(QStringLiteral("#ffffff")));
    QVERIFY(app.contains(QStringLiteral("#0a0a0a")));
    QVERIFY(app.contains(QStringLiteral("#d0d0d0")));
    QVERIFY(app.contains(QStringLiteral("qlineargradient")));
    QVERIFY(!app.contains(QStringLiteral("#83E700")));
    QVERIFY(!app.contains(QStringLiteral("#C70EA4")));
    QVERIFY(!app.contains(QStringLiteral("#E01B24")));
    QVERIFY(pages.contains(QStringLiteral("qlineargradient")));
    QVERIFY(pages.contains(QStringLiteral("color: #000000")));

    XThemeUse(QStringLiteral("nifty"));
    XThemePolish(palette);
    QCOMPARE(palette.color(QPalette::Window), QColor(QStringLiteral("#020202")));
    QCOMPARE(palette.color(QPalette::Base), QColor(QStringLiteral("#1C2023")));
    QCOMPARE(palette.color(QPalette::WindowText), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Text), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Link), QColor(QStringLiteral("#08D4F9")));
    QCOMPARE(palette.color(QPalette::Highlight), QColor(QStringLiteral("#08D4F9")));
    QCOMPARE(palette.color(QPalette::HighlightedText), QColor(QStringLiteral("#041208")));
    const QString nifty = XAppStyleSheet();
    const QString niftyPages = XPageStyleSheet();
    QVERIFY(nifty.contains(QStringLiteral("#020202")));
    QVERIFY(nifty.contains(QStringLiteral("#1C2023")));
    QVERIFY(nifty.contains(QStringLiteral("#83E700")));
    QVERIFY(nifty.contains(QStringLiteral("#08D4F9")));
    QVERIFY(!nifty.contains(QStringLiteral("#C70EA4")));
    QVERIFY(!niftyPages.contains(QStringLiteral("#C70EA4")));
    QVERIFY(!nifty.contains(QStringLiteral("#FF79C6")));
    QVERIFY(nifty.contains(QStringLiteral("qlineargradient")));
    QVERIFY(nifty.contains(QStringLiteral("#ffffff")));
    QVERIFY(!nifty.contains(QLatin1Char('@')));
    QVERIFY(niftyPages.contains(QStringLiteral("#83E700")));
    QVERIFY(XNavStyleSheet().contains(QStringLiteral("#83E700")));
    QVERIFY(XNavStyleSheet().contains(QStringLiteral("#041208")));

    XThemeUse(QStringLiteral("redblack"));
    XThemePolish(palette);
    QCOMPARE(palette.color(QPalette::Window), QColor(Qt::black));
    QCOMPARE(palette.color(QPalette::WindowText), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Text), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Highlight), QColor(QStringLiteral("#E01B24")));
    QCOMPARE(palette.color(QPalette::HighlightedText), QColor(Qt::white));
    QCOMPARE(palette.color(QPalette::Link), QColor(QStringLiteral("#FF4D4D")));
    const QString red = XAppStyleSheet();
    QVERIFY(red.contains(QStringLiteral("#E01B24")));
    QVERIFY(red.contains(QStringLiteral("#8B0000")));
    QVERIFY(red.contains(QStringLiteral("#000000")));
    QVERIFY(red.contains(QStringLiteral("#ffffff")));
    QVERIFY(!red.contains(QStringLiteral("#83E700")));
    QVERIFY(!red.contains(QLatin1Char('@')));
    QVERIFY(XPageStyleSheet().contains(QStringLiteral("#E01B24")));
    QVERIFY(XPageStyleSheet().contains(QStringLiteral("color: #ffffff")));
}

void ThemeTests::logos()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);

    XThemeUse(QStringLiteral("default"));
    QCOMPARE(XBrandLogoPath(), QStringLiteral(":/icons/xcointext"));
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/xferlogo"));
    QVERIFY(!QPixmap(XBrandLogoPath()).isNull());
    QVERIFY(!QPixmap(XHeroLogoPath()).isNull());

    XThemeUse(QStringLiteral("redblack"));
    QCOMPARE(XBrandLogoPath(), QStringLiteral(":/icons/xcointext"));
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/xferlogo"));

    XThemeUse(QStringLiteral("nifty"));
    QCOMPARE(XBrandLogoPath(), QStringLiteral(":/icons/nifty_logo"));
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/nifty_logo"));
    const QPixmap nifty(XBrandLogoPath());
    QVERIFY(!nifty.isNull());
    QCOMPARE(nifty.width(), 512);
    const QPixmap brand = XBrandLogoPixmap();
    QVERIFY(!brand.isNull());
    QVERIFY(brand.height() <= 88);
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/nifty_logo"));

    const char* plateThemes[] = {"default", "light", "dracula", "nord", "solarized", "gruvbox", "ocean", "redblack"};
    for (const char* id : plateThemes) {
        XThemeUse(QLatin1String(id));
        const QImage word = XBrandLogoPixmap().toImage();
        QVERIFY2(word.width() <= 210, id);
        QVERIFY2(word.pixelColor(1, 1).alpha() == 0, id);
        const QImage hero = XHeroLogoPixmap().toImage();
        QVERIFY2(hero.pixelColor(1, 1).alpha() == 0, id);
        QVERIFY2(hero.pixelColor(hero.width() / 2, hero.height() / 2).alpha() > 200, id);
    }
}

void ThemeTests::readableContrast()
{
    ThemeGuard guard;
    const QRegularExpression hex(QStringLiteral("#[0-9A-Fa-f]{6}"));
    QVERIFY(XThemeCount() >= 9);
    for (int i = 0; i < XThemeCount(); ++i) {
        XThemeUse(XThemeIdAt(i));
        QVERIFY(!XThemeLabelAt(i).isEmpty());
        QVERIFY(!XThemeSwatch(i).isNull());
        EXPECT_READABLE(XThemeColor("text"), XThemeColor("bg"));
        EXPECT_READABLE(XThemeColor("text"), XThemeColor("panel"));
        EXPECT_READABLE(XThemeColor("ink"), XThemeColor("page"));
        EXPECT_READABLE(XThemeColor("cardText"), XThemeColor("panel"));
        EXPECT_READABLE(XThemeColor("hint"), XThemeColor("panel"));
        EXPECT_READABLE(XThemeColor("muted"), XThemeColor("panel"));
        const QString surfaces[] = {
            XThemeCss("overviewCard"), XThemeCss("fill"), XThemeCss("hoverFill"),
            XThemeCss("btnBg"), XThemeCss("btnHover"), XThemeCss("pressed")
        };
        const char* inks[] = {"ink", "textOn", "textOn", "btnFg", "btnFg", "textOn"};
        for (int s = 0; s < 6; ++s) {
            QRegularExpressionMatchIterator it = hex.globalMatch(surfaces[s]);
            QVERIFY2(it.hasNext(), "theme surface has no color");
            while (it.hasNext()) {
                const QColor bg(it.next().captured());
                EXPECT_READABLE(XThemeColor(inks[s]), bg);
            }
        }
        QPalette palette;
        XThemePolish(palette);
        EXPECT_READABLE(palette.color(QPalette::WindowText), palette.color(QPalette::Window));
        EXPECT_READABLE(palette.color(QPalette::Text), palette.color(QPalette::Base));
        EXPECT_READABLE(palette.color(QPalette::HighlightedText), palette.color(QPalette::Highlight));
        EXPECT_READABLE(palette.color(QPalette::Link), palette.color(QPalette::Window));
    }
}

void ThemeTests::restoresNavPage()
{
    SettingsGuard guard;
    QVERIFY(guard.dir.isValid());

    QCOMPARE(XSavedNavPage(true), QStringLiteral("home"));
    QCOMPARE(XSavedNavPage(false), QStringLiteral("home"));

    XRememberNavPage(QStringLiteral("balances"));
    QCOMPARE(QSettings().value(QStringLiteral("strNavPage")).toString(), QStringLiteral("balances"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("balances"));
    QCOMPARE(XSavedNavPage(false), QStringLiteral("home"));

    XRememberNavPage(QStringLiteral("send"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("send"));

    XRememberNavPage(QStringLiteral("rpc"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("send"));

    QSettings().setValue(QStringLiteral("strNavPage"), QStringLiteral("missing"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("home"));

    QSettings().remove(QStringLiteral("strNavPage"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("home"));

    XRememberNavPage(QStringLiteral("home"));
    QCOMPARE(XSavedNavPage(true), QStringLiteral("home"));

    bool restored = false;
    QVERIFY(!XConsumeNavRestore(restored, false));
    QVERIFY(!restored);
    QVERIFY(XConsumeNavRestore(restored, true));
    QVERIFY(restored);
    QVERIFY(!XConsumeNavRestore(restored, true));
}
