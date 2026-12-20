// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TEST_LOTTERYCHARTSTESTS_H
#define RAVEN_QT_TEST_LOTTERYCHARTSTESTS_H

#include <QObject>

class LotteryChartsTests : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void oddsMath();
    void bucketAndCumulative();
    void paintSmoke();
    void pulseRunsOnlyWhenVisible();
};

#endif
