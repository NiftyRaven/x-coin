// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_THEMETESTS_H
#define RAVEN_QT_TEST_THEMETESTS_H

#include <QObject>

class ThemeTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void persistsAndMigrates();
    void palettesAndStyles();
    void logos();
    void readableContrast();
    void progressFill();
    void restoresNavPage();
    void navSectionsStartExpanded();
    void styleChrome();
    void qrModulesAreCrisp();
    void qrReceiveRequestHiDpi();
};

#endif
