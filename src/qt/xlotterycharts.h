// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_XLOTTERYCHARTS_H
#define RAVEN_QT_XLOTTERYCHARTS_H

#include <QString>
#include <QVector>
#include <QWidget>

#include <QtGlobal>

class QEvent;
class QHideEvent;
class QMouseEvent;
class QPaintEvent;
class QShowEvent;
class QTimer;

/** One lottery credit used by the chart helpers. Amount is xferons. */
struct XLotteryWin {
    qint64 time;
    qint64 amount;
    bool mature;
};

struct XLotteryOdds {
    int winnerCount;
    int activeNodes;
    int winnersUsed;
    double probability;
    int oneIn;
    bool valid;
    QString oneInText;
    QString percentText;
};

struct XLotteryDay {
    qint64 dayStart;
    int wins;
    qint64 amount;
};

struct XLotteryPoint {
    qint64 time;
    qint64 cumulative;
};

XLotteryOdds XLotteryComputeOdds(int winnerCount, int activeNodes);
QVector<XLotteryDay> XLotteryBucketDays(const QVector<XLotteryWin>& wins, qint64 now, int days = 30);
QVector<XLotteryPoint> XLotteryCumulative(const QVector<XLotteryWin>& wins, bool matureOnly = true);
int XLotteryDayWins(const QVector<XLotteryDay>& days);
qint64 XLotteryMatureTotal(const QVector<XLotteryWin>& wins);
int XLotteryPulseElapsed(qint64 tipTime, qint64 now);
double XLotteryPulseRatio(qint64 tipTime, qint64 now, int cadenceSeconds = 60);
QString XLotteryFormatXfer(qint64 amount);

class XLotteryOddsRing : public QWidget
{
public:
    explicit XLotteryOddsRing(QWidget* parent = 0);

    void setOdds(const XLotteryOdds& odds);
    void setParticipation(const QString& handle, bool eligible);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    XLotteryOdds odds;
    QString handle;
    bool eligible;
};

class XLotteryPulseBar : public QWidget
{
    Q_OBJECT

public:
    explicit XLotteryPulseBar(QWidget* parent = 0);

    void setTipTime(qint64 tipTime);
    void setNow(qint64 now);
    bool pulseActive() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private Q_SLOTS:
    void onTick();

private:
    void syncTimer();

    QTimer* timer;
    qint64 tipTime;
    qint64 nowOverride;
};

class XLotteryWinTimeline : public QWidget
{
public:
    explicit XLotteryWinTimeline(QWidget* parent = 0);

    void setDays(const QVector<XLotteryDay>& days);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int dayAt(const QPoint& pos) const;
    QRect plotRect() const;

    QVector<XLotteryDay> days;
    int hover;
};

class XLotterySparkline : public QWidget
{
public:
    explicit XLotterySparkline(QWidget* parent = 0);

    void setSeries(const QVector<XLotteryPoint>& series);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<XLotteryPoint> series;
};

#endif
