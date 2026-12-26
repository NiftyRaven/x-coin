// Copyright (c) 2026 The X Coin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_ASSETAREATESTS_H
#define RAVEN_QT_TEST_ASSETAREATESTS_H

#include <QObject>
#include <QTest>

/** The shared parts of the asset pages: amounts as text, the lists and the warning labels. */
class AssetAreaTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void amountTest();
    void listTest();
    void warningTest();
};

#endif // RAVEN_QT_TEST_ASSETAREATESTS_H
