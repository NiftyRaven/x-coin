// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_XTHEME_H
#define RAVEN_QT_XTHEME_H

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

class QPalette;
class QSettings;
class QWidget;

QString XPageStyleSheet();
void ApplyXPageTheme(QWidget* widget);
QString XNavStyleSheet();
QString XAppStyleSheet();

void XThemeUse(const QString& id);
QString XThemeId();
bool XThemeKnown(const QString& id);
int XThemeCount();
QString XThemeIdAt(int index);
QString XThemeLabelAt(int index);
QIcon XThemeSwatch(int index);

/** Read strTheme. If it is missing, fDarkModeEnabled false becomes Light and true or unset becomes Default. */
QString XThemeLoad(QSettings& settings);
void XThemeSave(QSettings& settings, const QString& id);

void XThemePolish(QPalette& palette);

QString XThemeCss(const char* name);
QColor XThemeColor(const char* name);

QString XBrandLogoPath();
QString XHeroLogoPath();
QPixmap XBrandLogoPixmap();
QPixmap XHeroLogoPixmap();

/** Last nav page. Home when the wallet is off or the saved id is unknown. */
QString XSavedNavPage(bool walletEnabled);
void XRememberNavPage(const QString& id);
/** Restore the saved page on the first wallet that actually loads, and not again. */
bool XConsumeNavRestore(bool& alreadyRestored, bool walletAdded);

#endif
