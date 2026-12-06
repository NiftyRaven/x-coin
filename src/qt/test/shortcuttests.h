// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_SHORTCUTTESTS_H
#define RAVEN_QT_TEST_SHORTCUTTESTS_H

#include <QObject>
#include <QTest>

class ShortcutTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void shortcutPath();
    void askedFlag();
    void linuxDesktopEntryText();
    void linuxShortcutFiles();
};

#endif // RAVEN_QT_TEST_SHORTCUTTESTS_H
