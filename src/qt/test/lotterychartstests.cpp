// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "lotterychartstests.h"

#include "xlotterycharts.h"
#include "xtheme.h"

#include <QDateTime>
#include <QImage>
#include <QPixmap>
#include <QTest>
#include <QtGlobal>

namespace {

struct ThemeGuard {
    QString previous;
    ThemeGuard() : previous(XThemeId()) {}
    ~ThemeGuard() { XThemeUse(previous); }
};

XLotteryWin Win(qint64 time, qint64 amount, bool mature)
{
    XLotteryWin win;
    win.time = time;
    win.amount = amount;
    win.mature = mature;
    return win;
}

bool Painted(const QPixmap& pix)
{
    if (pix.isNull() || pix.width() <= 0 || pix.height() <= 0)
        return false;
    const QImage image = pix.toImage();
    const QRgb first = image.pixel(0, 0);
    for (int y = 0; y < image.height(); y += qMax(1, image.height() / 12)) {
        for (int x = 0; x < image.width(); x += qMax(1, image.width() / 12)) {
            if (image.pixel(x, y) != first)
                return true;
        }
    }
    return image.width() > 0 && image.height() > 0;
}

bool PaintAll(bool populated)
{
    XLotteryOddsRing ring;
    XLotteryPulseBar pulse;
    XLotteryWinTimeline timeline;
    XLotterySparkline spark;

    ring.resize(188, 188);
    pulse.resize(320, 28);
    timeline.resize(420, 160);
    spark.resize(420, 128);

    if (populated) {
        ring.setOdds(XLotteryComputeOdds(1, 40));
        ring.setParticipation(QStringLiteral("niftyraven"), true);
        pulse.setTipTime(1700000000);
        pulse.setNow(1700000030);
        QVector<XLotteryWin> wins;
        wins << Win(1700000000 - 2 * 86400, 1250LL * 100000000LL, true)
             << Win(1700000000 - 86400, 1250LL * 100000000LL, true)
             << Win(1700000000, 500LL * 100000000LL, false);
        timeline.setDays(XLotteryBucketDays(wins, 1700000000, 30));
        spark.setSeries(XLotteryCumulative(wins, true));
    } else {
        ring.setOdds(XLotteryComputeOdds(1, 0));
        ring.setParticipation(QString(), false);
        pulse.setTipTime(0);
        pulse.setNow(1700000000);
        timeline.setDays(XLotteryBucketDays(QVector<XLotteryWin>(), 1700000000, 30));
        spark.setSeries(XLotteryCumulative(QVector<XLotteryWin>(), true));
    }

    return Painted(ring.grab()) && Painted(pulse.grab()) && Painted(timeline.grab()) && Painted(spark.grab());
}

} // namespace

void LotteryChartsTests::oddsMath()
{
    const XLotteryOdds normal = XLotteryComputeOdds(1, 100);
    QVERIFY(normal.valid);
    QCOMPARE(normal.winnersUsed, 1);
    QCOMPARE(normal.oneIn, 100);
    QCOMPARE(normal.oneInText, QStringLiteral("1 in 100"));
    QCOMPARE(normal.percentText, QStringLiteral("1%"));
    QVERIFY(qAbs(normal.probability - 0.01) < 1e-12);

    const XLotteryOdds two = XLotteryComputeOdds(2, 100);
    QVERIFY(two.valid);
    QCOMPARE(two.oneIn, 50);
    QCOMPARE(two.percentText, QStringLiteral("2%"));

    const XLotteryOdds none = XLotteryComputeOdds(1, 0);
    QVERIFY(!none.valid);
    QCOMPARE(none.probability, 0.0);
    QCOMPARE(none.oneIn, 0);
    QCOMPARE(none.oneInText, QStringLiteral("—"));
    QCOMPARE(none.percentText, QStringLiteral("—"));
    QVERIFY(none.probability == none.probability);

    const XLotteryOdds negative = XLotteryComputeOdds(3, -4);
    QVERIFY(!negative.valid);
    QCOMPARE(negative.probability, 0.0);

    const XLotteryOdds clamped = XLotteryComputeOdds(8, 5);
    QVERIFY(clamped.valid);
    QCOMPARE(clamped.winnersUsed, 5);
    QCOMPARE(clamped.oneIn, 1);
    QCOMPARE(clamped.percentText, QStringLiteral("100%"));
    QVERIFY(qAbs(clamped.probability - 1.0) < 1e-12);

    const XLotteryOdds zeroWinners = XLotteryComputeOdds(0, 12);
    QVERIFY(!zeroWinners.valid);
    QCOMPARE(zeroWinners.probability, 0.0);
}

void LotteryChartsTests::bucketAndCumulative()
{
    const qint64 now = QDateTime(QDate(2026, 12, 20), QTime(15, 0), Qt::UTC).toSecsSinceEpoch();
    QVector<XLotteryWin> wins;
    wins << Win(now - 40 * 86400, 100, true)
         << Win(now - 2 * 86400, 200, true)
         << Win(now - 2 * 86400 + 30, 50, false)
         << Win(now, 300, true)
         << Win(now + 2 * 86400, 400, true);

    const QVector<XLotteryDay> days = XLotteryBucketDays(wins, now, 30);
    QCOMPARE(days.size(), 30);
    QCOMPARE(XLotteryDayWins(days), 3);
    QCOMPARE(days.last().wins, 1);
    QCOMPARE(days.last().amount, qint64(300));
    QCOMPARE(days.at(27).wins, 2);
    QCOMPARE(days.at(27).amount, qint64(250));
    QCOMPARE(days.first().wins, 0);

    const QVector<XLotteryPoint> mature = XLotteryCumulative(wins, true);
    QCOMPARE(mature.size(), 4);
    QVERIFY(mature.at(0).time <= mature.at(1).time);
    QVERIFY(mature.at(1).time <= mature.at(2).time);
    QVERIFY(mature.at(2).time <= mature.at(3).time);
    QCOMPARE(mature.at(0).cumulative, qint64(100));
    QCOMPARE(mature.at(1).cumulative, qint64(300));
    QCOMPARE(mature.at(2).cumulative, qint64(600));
    QCOMPARE(mature.at(3).cumulative, qint64(1000));
    QCOMPARE(XLotteryMatureTotal(wins), qint64(1000));

    const QVector<XLotteryPoint> all = XLotteryCumulative(wins, false);
    QCOMPARE(all.size(), 5);
    QCOMPARE(all.last().cumulative, qint64(1050));

    const QVector<XLotteryPoint> empty = XLotteryCumulative(QVector<XLotteryWin>(), true);
    QVERIFY(empty.isEmpty());
}

void LotteryChartsTests::paintSmoke()
{
    ThemeGuard guard;
    const char* themes[] = {"default", "light"};
    for (int i = 0; i < 2; ++i) {
        XThemeUse(QLatin1String(themes[i]));
        QVERIFY(PaintAll(false));
        QVERIFY(PaintAll(true));
    }
}

void LotteryChartsTests::pulseRunsOnlyWhenVisible()
{
    XLotteryPulseBar pulse;
    pulse.resize(320, 28);
    QVERIFY(!pulse.pulseActive());
    pulse.show();
    QVERIFY(pulse.isVisible());
    QVERIFY(pulse.pulseActive());
    pulse.hide();
    QVERIFY(!pulse.isVisible());
    QVERIFY(!pulse.pulseActive());
}
