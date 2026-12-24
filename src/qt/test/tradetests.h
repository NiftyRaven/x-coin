// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_TRADETESTS_H
#define RAVEN_QT_TEST_TRADETESTS_H

#include <QObject>
#include <QTest>

class TradeTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();

    void createTest();
    void takeTest();
    void fileTest();
    void myOffersTest();
    void swapTest();
    void xcoinTokenTest();
    void refundTimerTest();
    void accessibilityTest();
    void contrastTest();
    void coreTest();
    void screenshots();
};

#endif // RAVEN_QT_TEST_TRADETESTS_H
