// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_ASSETVIEWTESTS_H
#define RAVEN_QT_TEST_ASSETVIEWTESTS_H

#include <QObject>
#include <QTest>

/** Wallet views of assets and transactions that need no wallet: their filters and helpers. */
class AssetViewTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void hiddenAssetsTest();
    void filteredTotalTest();
    void incomingNotificationTest();
};

#endif // RAVEN_QT_TEST_ASSETVIEWTESTS_H
