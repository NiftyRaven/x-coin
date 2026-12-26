// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "themetests.h"

#if defined(HAVE_CONFIG_H)
#include "config/raven-config.h"
#endif

#include "guiutil.h"
#include "xtheme.h"

#ifdef USE_QRCODE
#include <qrencode.h>
#endif

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QCoreApplication>
#include <QPainter>
#include <QPalette>
#include <QRectF>
#include <QRegularExpression>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QStyle>
#include <QStyleOptionButton>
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
    QCOMPARE(XThemeCss("btnBg"), QStringLiteral("#fafafa"));
    QCOMPARE(XThemeCss("btnFg"), QStringLiteral("#18181b"));
    QVERIFY(!XThemeCss("fill").contains(QStringLiteral("qlineargradient")));
    QVERIFY(!XThemeCss("btnBg").contains(QStringLiteral("qlineargradient")));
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
    QVERIFY(!app.contains(QStringLiteral("qlineargradient")));
    QVERIFY(app.contains(QStringLiteral("border-radius: 0px")));
    QVERIFY(!app.contains(QStringLiteral("border-radius: 8px")));
    QVERIFY(app.contains(QStringLiteral("selection-background-color: #ffffff")));
    QVERIFY(!app.contains(QStringLiteral("#83E700")));
    QVERIFY(!app.contains(QStringLiteral("#C70EA4")));
    QVERIFY(!app.contains(QStringLiteral("#E01B24")));
    QVERIFY(!pages.contains(QStringLiteral("qlineargradient")));
    QVERIFY(pages.contains(QStringLiteral("QComboBox::down-arrow")));
    QVERIFY(pages.contains(QStringLiteral("QAbstractSpinBox")));
    QVERIFY(pages.contains(QStringLiteral("QTreeView::indicator")));
    QVERIFY(!pages.contains(QStringLiteral("border-radius: 12px")));
    QVERIFY(!pages.contains(QStringLiteral("border-radius: 8px")));
    QVERIFY(!XNavStyleSheet().contains(QStringLiteral("border-radius")));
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
    const QPixmap baseWord(QStringLiteral(":/icons/xcointext"));
    const QPixmap baseHero(QStringLiteral(":/icons/xferlogo"));
    QVERIFY(!baseWord.isNull());
    QVERIFY(!baseHero.isNull());
    QCOMPARE(XBrandLogoPixmap().size(), baseWord.size());
    QCOMPARE(XHeroLogoPixmap().size(), baseHero.size());
    QCOMPARE(XHeroLogoPixmap().toImage().pixelColor(baseHero.width() / 2, baseHero.height() / 2),
             baseHero.toImage().pixelColor(baseHero.width() / 2, baseHero.height() / 2));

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

    const QImage lampyLogo(QStringLiteral(":/icons/lampy-logo"));
    const QImage corvusLogo(QStringLiteral(":/icons/corvus-logo"));
    QVERIFY(!lampyLogo.isNull());
    QVERIFY(!corvusLogo.isNull());
    QCOMPARE(lampyLogo.width(), 512);
    QCOMPARE(lampyLogo.height(), 512);
    QCOMPARE(corvusLogo.width(), 512);
    QCOMPARE(corvusLogo.height(), 512);

    XThemeUse(QStringLiteral("lampy"));
    QCOMPARE(XBrandLogoPath(), QStringLiteral(":/icons/lampy-logo"));
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/lampy-logo"));
    QVERIFY(!XBrandLogoPixmap().isNull());
    QVERIFY(XBrandLogoPixmap().height() <= 88);
    QVERIFY(!XHeroLogoPixmap().isNull());

    XThemeUse(QStringLiteral("corvus"));
    QCOMPARE(XBrandLogoPath(), QStringLiteral(":/icons/corvus-logo"));
    QCOMPARE(XHeroLogoPath(), QStringLiteral(":/icons/corvus-logo"));
    QVERIFY(!XBrandLogoPixmap().isNull());
    QVERIFY(XBrandLogoPixmap().height() <= 88);
    QVERIFY(!XHeroLogoPixmap().isNull());

    const char* plateThemes[] = {"light", "dracula", "nord", "solarized", "gruvbox", "ocean", "redblack"};
    for (const char* id : plateThemes) {
        XThemeUse(QLatin1String(id));
        const QImage word = XBrandLogoPixmap().toImage();
        QVERIFY2(word.width() <= 210, id);
        QVERIFY2(word.width() > 80, id);
        QVERIFY2(word.pixelColor(1, 1).alpha() == 0, id);
        const QImage hero = XHeroLogoPixmap().toImage();
        QVERIFY2(hero.pixelColor(1, 1).alpha() == 0, id);
        QVERIFY2(hero.pixelColor(hero.width() / 2, hero.height() / 2).alpha() > 200, id);
        int minRed = 255;
        int maxRed = 0;
        int opaque = 0;
        for (int y = hero.height() / 2 - 40; y <= hero.height() / 2 + 40; y += 8) {
            for (int x = hero.width() / 2 - 40; x <= hero.width() / 2 + 40; x += 8) {
                const QColor pixel = hero.pixelColor(x, y);
                if (pixel.alpha() < 200)
                    continue;
                ++opaque;
                minRed = qMin(minRed, pixel.red());
                maxRed = qMax(maxRed, pixel.red());
            }
        }
        QVERIFY2(opaque > 8, id);
        QVERIFY2(maxRed - minRed > 30, id);
    }
}

void ThemeTests::progressFill()
{
    const int maximum = 1000000000;
    const int width = 420;
    const int forty = int(qint64(maximum) * 4 / 10);
    const int ninety = int(qint64(maximum) * 9 / 10);
    const int samples[] = {0, 1, maximum / 10, forty, maximum / 2, ninety, maximum - 1, maximum};
    const int borders[][3] = {{1, 1, 0}, {1, 1, 1}, {1, 0, 1}};
    for (int b = 0; b < 3; ++b) {
        const int border = borders[b][0];
        const int padding = borders[b][1];
        const int margin = borders[b][2];
        const int inner = width - 2 * (border + padding);
        for (int value : samples) {
            const int split = GUIUtil::ProgressTextSplit(0, maximum, value, width, border, padding, margin);
            QVERIFY(split >= 0);
            QVERIFY(split <= width);
            const double ratio = double(value) / double(maximum);
            const int chunk = int(double(inner) * ratio);
            const int expect = chunk <= margin ? 0 : border + padding + chunk - margin;
            QCOMPARE(split, expect);
        }
    }
    QCOMPARE(GUIUtil::ProgressTextSplit(0, maximum, maximum / 2, width, 0, 0, 0), width / 2);
    QCOMPARE(GUIUtil::ProgressTextSplit(0, maximum, forty, 420, 1, 1, 1), 167);
}

void ThemeTests::readableContrast()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);
    const QRegularExpression hex(QStringLiteral("#[0-9A-Fa-f]{6}"));
    QVERIFY(XThemeCount() >= 11);
    QVERIFY(XThemeKnown(QStringLiteral("lampy")));
    QVERIFY(XThemeKnown(QStringLiteral("corvus")));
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

        const QColor select = XThemeColor("select");
        const QColor selectText = XThemeColor("selectText");
        QVERIFY2(select.isValid() && selectText.isValid(), "selection colors must be solid");
        EXPECT_READABLE(selectText, select);
        const QString app = XAppStyleSheet();
        const QString pages = XPageStyleSheet();
        const QString sel = QStringLiteral("selection-background-color: ") + XThemeCss("select");
        QVERIFY2(app.contains(sel), qPrintable(XThemeId() + QLatin1Char(' ') + sel));
        QVERIFY2(pages.contains(sel), qPrintable(XThemeId() + QLatin1Char(' ') + sel));
        QVERIFY(!app.contains(QStringLiteral("selection-background-color: qlineargradient")));
        QVERIFY(!pages.contains(QStringLiteral("selection-background-color: qlineargradient")));

        const QColor negative = XThemeColor("negative");
        QVERIFY(negative.isValid());
        const QString cards[] = {XThemeCss("overviewCard"), XThemeCss("alt"), XThemeCss("assetCard")};
        for (const QString& card : cards) {
            QRegularExpressionMatchIterator stops = hex.globalMatch(card);
            QVERIFY2(stops.hasNext(), "card background has no color");
            while (stops.hasNext())
                EXPECT_READABLE(negative, QColor(stops.next().captured()));
        }
        EXPECT_READABLE(negative, palette.color(QPalette::AlternateBase));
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

void ThemeTests::navSectionsStartExpanded()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);
    XThemeUse(QStringLiteral("default"));
    const QString base = XAppStyleSheet();
    QVERIFY(base.contains(QStringLiteral("QScrollBar::handle:vertical")));
    QVERIFY(base.contains(QStringLiteral("min-height: 20px")));
    QVERIFY(base.contains(QStringLiteral("min-width: 20px")));
    QVERIFY(!base.contains(QStringLiteral("margin: 2px")));
    XThemeUse(QStringLiteral("nord"));
    const QString nord = XAppStyleSheet();
    QVERIFY(nord.contains(QStringLiteral("QScrollBar::handle:vertical")));
    QVERIFY(nord.contains(QStringLiteral("QScrollBar::add-page:vertical")));
    QVERIFY(nord.contains(QStringLiteral("QScrollBar::sub-page:vertical")));
    for (int i = 0; i < XThemeCount(); ++i) {
        XThemeUse(XThemeIdAt(i));
        const QColor handle = XThemeColor("scroll");
        const QColor track = XThemeColor("bg");
        QVERIFY2(handle.isValid() && track.isValid(), "scrollbar colors did not parse");
        if (Contrast(handle, track) < 3.0)
            QFAIL(qPrintable(QStringLiteral("%1 scrollbar %2 on %3 contrast %4")
                                 .arg(XThemeId(), handle.name(), track.name())
                                 .arg(Contrast(handle, track))));
    }
}

void ThemeTests::styleChrome()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);
    QVERIFY(XThemeCount() >= 11);
    for (int i = 0; i < XThemeCount(); ++i) {
        XThemeUse(XThemeIdAt(i));
        const QString app = XAppStyleSheet();
        const QString pages = XPageStyleSheet();
        QVERIFY2(!app.contains(QLatin1Char('@')), qPrintable(XThemeId() + QStringLiteral(" app leftover token")));
        QVERIFY2(!pages.contains(QLatin1Char('@')), qPrintable(XThemeId() + QStringLiteral(" pages leftover token")));
        QVERIFY2(app.contains(QStringLiteral("QComboBox::down-arrow")), qPrintable(XThemeId()));
        QVERIFY2(app.contains(QStringLiteral("QAbstractSpinBox")), qPrintable(XThemeId()));
        QVERIFY2(app.contains(QStringLiteral("QTreeView::indicator")), qPrintable(XThemeId()));
        QVERIFY2(pages.contains(QStringLiteral("QComboBox::down-arrow")), qPrintable(XThemeId()));
        QVERIFY2(pages.contains(QStringLiteral("QAbstractSpinBox")), qPrintable(XThemeId()));
        QVERIFY2(pages.contains(QStringLiteral("QTreeView::indicator")), qPrintable(XThemeId()));
        QVERIFY2(app.contains(QStringLiteral("QTreeWidget::indicator")), qPrintable(XThemeId()));
        if (XThemeId() == QLatin1String("default")) {
            QVERIFY(app.contains(QStringLiteral("border-radius: 0px")));
            QVERIFY(!pages.contains(QStringLiteral("border-radius: 12px")));
        } else {
            QVERIFY2(pages.contains(QStringLiteral("border-radius: 12px")), qPrintable(XThemeId()));
            QVERIFY2(app.contains(QStringLiteral("border-radius: 12px")), qPrintable(XThemeId()));
        }
        QVERIFY2(app.contains(XThemeCss("fieldFocus")), qPrintable(XThemeId() + QStringLiteral(" missing fieldFocus")));
        QVERIFY2(app.contains(QStringLiteral("url(\"")), qPrintable(XThemeId() + QStringLiteral(" app cache urls must be quoted")));
        QVERIFY2(pages.contains(QStringLiteral("url(\"")), qPrintable(XThemeId() + QStringLiteral(" pages cache urls must be quoted")));
        const QRegularExpression quotedUrl(QStringLiteral("url\\(\"([^\"]+)\"\\)"));
        const QRegularExpressionMatch match = quotedUrl.match(app);
        QVERIFY2(match.hasMatch(), qPrintable(XThemeId() + QStringLiteral(" missing quoted cache url")));
        QVERIFY2(QFile::exists(match.captured(1)), qPrintable(match.captured(1)));
    }

    QTemporaryDir spacedRoot;
    QVERIFY(spacedRoot.isValid());
    const QString spacedDir = spacedRoot.filePath(QStringLiteral("First Last"));
    QVERIFY(QDir().mkpath(spacedDir));
    XThemeUse(QStringLiteral("default"));
    const QRegularExpression quotedUrl(QStringLiteral("url\\(\"([^\"]+)\"\\)"));
    const QRegularExpressionMatch match = quotedUrl.match(XAppStyleSheet());
    QVERIFY(match.hasMatch());
    const QString spacedCopy = spacedDir + QStringLiteral("/combo-down.png");
    QVERIFY(QFile::copy(match.captured(1), spacedCopy));
    QVERIFY(QFile::exists(spacedCopy));
    QVERIFY(spacedCopy.contains(QLatin1Char(' ')));
    const QString spacedCss = QStringLiteral("QComboBox::down-arrow { image: url(\"%1\"); width: 12px; height: 8px; }").arg(spacedCopy);
    QVERIFY(spacedCss.contains(QStringLiteral("url(\"")));
    QVERIFY(QImage(spacedCopy).width() > 0);
    QComboBox combo;
    combo.addItem(QStringLiteral("asset"));
    combo.setStyleSheet(spacedCss);
    QCOMPARE(combo.styleSheet(), spacedCss);
}

// A plain QCheckBox, with the application style sheet (older wallet forms)
// and as QCheckBox#xcheck with the page style sheet, must show a tick when
// checked on every theme: the checked indicator has a filled box that
// stands out from the theme background, with background-coloured tick
// pixels inside it, and it differs from the unchecked indicator.
void ThemeTests::checkBoxTickShows()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);
    const QString shots = QString::fromLocal8Bit(qgetenv("ASSET_SCREENSHOTS"));
    const int cell = 300;
    const int rowHeight = 44;
    QImage sheet(cell * 4, rowHeight * XThemeCount(), QImage::Format_ARGB32_Premultiplied);
    sheet.fill(Qt::gray);
    QStringList problems;
    for (int i = 0; i < XThemeCount(); ++i) {
        XThemeUse(XThemeIdAt(i));
        const QColor bg = XThemeColor("bg");
        const QString css[] = {XAppStyleSheet(), XPageStyleSheet()};
        for (int page = 0; page < 2; ++page) {
            QImage grabbed[2];
            QRect indicator;
            for (int checked = 0; checked < 2; ++checked) {
                QWidget host;
                host.setAttribute(Qt::WA_DontShowOnScreen, true);
                host.setStyleSheet((page ? css[1] : css[0]) + QStringLiteral(" QWidget#host { background: %1; }").arg(bg.name()));
                host.setObjectName(QStringLiteral("host"));
                QCheckBox* box = new QCheckBox(QStringLiteral("Subtract fee from amount"), &host);
                if (page)
                    box->setObjectName(QStringLiteral("xcheck"));
                box->setChecked(checked == 1);
                host.resize(cell, rowHeight);
                box->setGeometry(10, 8, cell - 20, rowHeight - 16);
                host.show();
                host.ensurePolished();
                box->ensurePolished();
                QStyleOptionButton option;
                option.initFrom(box);
                indicator = box->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, box).translated(box->pos());
                grabbed[checked] = host.grab().toImage().convertToFormat(QImage::Format_ARGB32);
                QPainter painter(&sheet);
                painter.drawImage(QPoint((page * 2 + checked) * cell, i * rowHeight), grabbed[checked]);
            }
            const QString where = XThemeId() + (page ? QStringLiteral(" page xcheck") : QStringLiteral(" app"));
            if (indicator.width() < 8 || indicator.height() < 8) {
                problems << where + QStringLiteral(": no indicator rect");
                continue;
            }
            // Inside the border: the checked box is filled with a colour that
            // stands out from the background, apart from the tick, which shows
            // the background.
            const QRect inner = indicator.adjusted(3, 3, -3, -3);
            int fillOn = 0, fillOff = 0, tick = 0;
            for (int y = inner.top(); y <= inner.bottom(); ++y) {
                for (int x = inner.left(); x <= inner.right(); ++x) {
                    const double on = Contrast(QColor::fromRgb(grabbed[1].pixel(x, y)), bg);
                    const double off = Contrast(QColor::fromRgb(grabbed[0].pixel(x, y)), bg);
                    if (on >= 3.0)
                        ++fillOn;
                    if (off >= 3.0)
                        ++fillOff;
                    if (on < 1.5)
                        ++tick;
                }
            }
            const int area = inner.width() * inner.height();
            if (fillOn - fillOff < area / 3 || tick < 4 || tick > area / 2)
                problems << QStringLiteral("%1: filled %2 of %3 (unchecked %4), tick %5")
                                .arg(where).arg(fillOn).arg(area).arg(fillOff).arg(tick);
        }
    }
    if (!shots.isEmpty()) {
        QDir().mkpath(shots);
        sheet.scaled(sheet.size() * 2, Qt::IgnoreAspectRatio, Qt::FastTransformation)
            .save(shots + QStringLiteral("/theme-checkbox-ticks.png"));
    }
    QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("; "))));
}

#ifdef USE_QRCODE
static int QrModuleSize(const QImage& image)
{
    int firstDark = -1;
    for (int x = 0; x < image.width(); ++x) {
        if (image.pixel(x, 0) == qRgb(0, 0, 0))
            return 0;
        if (firstDark < 0) {
            for (int y = 0; y < image.height(); ++y) {
                if (image.pixel(x, y) == qRgb(0, 0, 0)) {
                    firstDark = x;
                    break;
                }
            }
        }
    }
    if (firstDark <= 0)
        return 0;
    return firstDark / 4;
}

static bool QrPixelInOverlay(int x, int y, int width, int dataPx)
{
    const int plate = dataPx * 20 / 100;
    const int x0 = (width - plate) / 2;
    const int y0 = (width - plate) / 2;
    return x >= x0 && y >= y0 && x < x0 + plate && y < y0 + plate;
}

void ThemeTests::qrModulesAreCrisp()
{
    Q_INIT_RESOURCE(raven);
    const QImage image = GUIUtil::MakeQrImage(QStringLiteral("XCoinQR"), 220, 1.0);
    QVERIFY(!image.isNull());
    QVERIFY(image.width() == image.height());
    QCOMPARE(image.pixel(0, 0), qRgb(255, 255, 255));
    QCOMPARE(image.pixel(image.width() - 1, image.height() - 1), qRgb(255, 255, 255));

    const int module = QrModuleSize(image);
    QVERIFY(module >= 1);
    QCOMPARE(image.width() % module, 0);
    const int quiet = 4 * module;
    const int dataPx = image.width() - 2 * quiet;
    QVERIFY(dataPx > 0);

    bool sawDark = false;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (QrPixelInOverlay(x, y, image.width(), dataPx))
                continue;
            const QRgb pixel = image.pixel(x, y);
            QVERIFY(pixel == qRgb(0, 0, 0) || pixel == qRgb(255, 255, 255));
            if (pixel == qRgb(0, 0, 0))
                sawDark = true;
        }
    }
    QVERIFY(sawDark);

    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < quiet; ++x) {
            QCOMPARE(image.pixel(x, y), qRgb(255, 255, 255));
            QCOMPARE(image.pixel(image.width() - 1 - x, y), qRgb(255, 255, 255));
        }
    }
    for (int x = 0; x < image.width(); ++x) {
        for (int y = 0; y < quiet; ++y) {
            QCOMPARE(image.pixel(x, y), qRgb(255, 255, 255));
            QCOMPARE(image.pixel(x, image.height() - 1 - y), qRgb(255, 255, 255));
        }
    }

    for (int y = 0; y < image.height(); y += module) {
        for (int x = 0; x < image.width(); x += module) {
            if (QrPixelInOverlay(x, y, image.width(), dataPx))
                continue;
            const QRgb first = image.pixel(x, y);
            QVERIFY(first == qRgb(0, 0, 0) || first == qRgb(255, 255, 255));
            for (int dy = 0; dy < module; ++dy) {
                for (int dx = 0; dx < module; ++dx) {
                    if (QrPixelInOverlay(x + dx, y + dy, image.width(), dataPx))
                        continue;
                    QCOMPARE(image.pixel(x + dx, y + dy), first);
                }
            }
        }
    }
}

void ThemeTests::qrReceiveRequestHiDpi()
{
    Q_INIT_RESOURCE(raven);
    const qreal dpr = 2.0;
    const QImage qrImage = GUIUtil::MakeQrImage(QStringLiteral("XCoinReceiveRequest"), 300, dpr);
    QVERIFY(!qrImage.isNull());
    QCOMPARE(qrImage.devicePixelRatio(), dpr);

    const int qrPx = qrImage.width();
    QImage qrAddrImage(qrPx, qrPx + int(20 * dpr + 0.5), QImage::Format_RGB32);
    qrAddrImage.fill(0xffffff);
    QPainter painter(&qrAddrImage);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QRectF(0, 0, qrPx, qrPx), qrImage);
    painter.end();

    int rightmost = -1;
    int bottommost = -1;
    int dark = 0;
    for (int y = 0; y < qrPx; ++y) {
        for (int x = 0; x < qrPx; ++x) {
            if (qrAddrImage.pixel(x, y) != qRgb(0, 0, 0))
                continue;
            ++dark;
            rightmost = qMax(rightmost, x);
            bottommost = qMax(bottommost, y);
        }
    }
    QVERIFY(dark > 0);
    QVERIFY2(rightmost > qrPx * 3 / 4, "HiDPI QR was shrunk into the left half of the canvas");
    QVERIFY2(bottommost > qrPx * 3 / 4, "HiDPI QR was shrunk into the top half of the canvas");
}

static QImage RenderPlainQr(const QString& payload, int targetPx, qreal dpr)
{
    QRcode* code = QRcode_encodeString(payload.toUtf8().constData(), 0, QR_ECLEVEL_H, QR_MODE_8, 1);
    if (!code)
        return QImage();
    const int quiet = 4;
    const int modules = code->width + quiet * 2;
    const int pixelTarget = qMax(1, int(targetPx * dpr + 0.5));
    const int scale = qMax(1, pixelTarget / modules);
    QImage image(modules * scale, modules * scale, QImage::Format_RGB32);
    image.fill(0xffffffff);
    unsigned char* p = code->data;
    for (int y = 0; y < code->width; ++y) {
        for (int x = 0; x < code->width; ++x) {
            if (*p & 1) {
                const int left = (x + quiet) * scale;
                const int top = (y + quiet) * scale;
                for (int dy = 0; dy < scale; ++dy) {
                    QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(top + dy));
                    for (int dx = 0; dx < scale; ++dx)
                        line[left + dx] = 0xff000000;
                }
            }
            ++p;
        }
    }
    QRcode_free(code);
    return image;
}

static void CheckFinder(const QImage& image, int originX, int originY, int module)
{
    for (int my = 0; my < 7; ++my) {
        for (int mx = 0; mx < 7; ++mx) {
            const bool dark = mx == 0 || my == 0 || mx == 6 || my == 6 || (mx >= 2 && mx <= 4 && my >= 2 && my <= 4);
            const QRgb expect = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);
            QCOMPARE(image.pixel(originX + mx * module + module / 2, originY + my * module + module / 2), expect);
        }
    }
}

void ThemeTests::qrLogoOverlay()
{
    ThemeGuard guard;
    Q_INIT_RESOURCE(raven);
    const char* themes[] = {"default", "nifty", "lampy", "corvus"};
    const qreal dprs[] = {1.0, 2.0};
    for (const char* id : themes) {
        XThemeUse(QLatin1String(id));
        QVERIFY2(!XHeroLogoPixmap().isNull(), id);
        for (qreal dpr : dprs) {
            const QString payload = QStringLiteral("XCoinThemeQrLogo");
            const int targetPx = 240;
            const QImage image = GUIUtil::MakeQrImage(payload, targetPx, dpr);
            const QImage plain = RenderPlainQr(payload, targetPx, dpr);
            QVERIFY2(!image.isNull() && !plain.isNull(), id);
            QCOMPARE(image.size(), plain.size());
            QCOMPARE(image.devicePixelRatio(), dpr);

            const int module = QrModuleSize(plain);
            QVERIFY(module >= 1);
            const int quiet = 4 * module;
            const int dataPx = image.width() - 2 * quiet;
            QVERIFY(dataPx > 0);

            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < quiet; ++x) {
                    QCOMPARE(image.pixel(x, y), qRgb(255, 255, 255));
                    QCOMPARE(image.pixel(image.width() - 1 - x, y), qRgb(255, 255, 255));
                }
            }
            for (int x = 0; x < image.width(); ++x) {
                for (int y = 0; y < quiet; ++y) {
                    QCOMPARE(image.pixel(x, y), qRgb(255, 255, 255));
                    QCOMPARE(image.pixel(x, image.height() - 1 - y), qRgb(255, 255, 255));
                }
            }

            CheckFinder(image, quiet, quiet, module);
            CheckFinder(image, quiet + dataPx - 7 * module, quiet, module);
            CheckFinder(image, quiet, quiet + dataPx - 7 * module, module);

            int minX = image.width();
            int minY = image.height();
            int maxX = -1;
            int maxY = -1;
            int changed = 0;
            bool sawLogo = false;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (image.pixel(x, y) == plain.pixel(x, y))
                        continue;
                    ++changed;
                    minX = qMin(minX, x);
                    minY = qMin(minY, y);
                    maxX = qMax(maxX, x);
                    maxY = qMax(maxY, y);
                    if (image.pixel(x, y) != qRgb(0, 0, 0) && image.pixel(x, y) != qRgb(255, 255, 255))
                        sawLogo = true;
                }
            }
            QVERIFY2(changed > 0, id);
            QVERIFY2(sawLogo, id);
            const int overlayW = maxX - minX + 1;
            const int overlayH = maxY - minY + 1;
            QVERIFY2(overlayW <= dataPx * 20 / 100, id);
            QVERIFY2(overlayH <= dataPx * 20 / 100, id);
            QVERIFY2(minX >= quiet && minY >= quiet, id);
            QVERIFY2(maxX < quiet + dataPx && maxY < quiet + dataPx, id);
            QVERIFY(qAbs((minX + maxX) / 2 - image.width() / 2) <= module);
            QVERIFY(qAbs((minY + maxY) / 2 - image.height() / 2) <= module);

            const int cx = image.width() / 2;
            const int cy = image.height() / 2;
            QCOMPARE(image.pixel(cx - overlayW / 2 + 1, cy), qRgb(255, 255, 255));
        }
    }
}
#endif
