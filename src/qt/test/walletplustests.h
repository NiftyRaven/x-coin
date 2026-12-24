// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_WALLETPLUSTESTS_H
#define RAVEN_QT_TEST_WALLETPLUSTESTS_H

#include <QObject>
#include <QTest>

/** The wallet tools that Electrum has (feat/qt-wallet-plus), with fake backends */
class WalletPlusTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // PSBT
    void psbtInfoTest();
    void psbtCallsTest();
    void psbtFileTest();
    void psbtDialogTest();
    void psbtErrorTest();
    void psbtAccessibilityTest();
    void psbtSendButtonTest();
    void psbtXSendTest();
    void psbtNodeShapeTest();
    void psbtScreenshots();
    // Addresses
    void addressFilterTest();
    void addressLabelTest();
    void addressAccessibilityTest();
    void addressScreenshots();
    // Watch-only
    void watchOnlyCallTest();
    void watchOnlyDialogTest();
    void watchOnlyScreenshots();
};

#endif // RAVEN_QT_TEST_WALLETPLUSTESTS_H
