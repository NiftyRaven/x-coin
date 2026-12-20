// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "xlotterycharts.h"

#include "utiltime.h"
#include "xtheme.h"

#include <QDateTime>
#include <QEvent>
#include <QHideEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QShowEvent>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>

static const qint64 kXferCoin = 100000000;
static const int kPulseCadence = 60;

static QColor ThemeOr(const char* name, const QColor& fallback)
{
    const QColor color = XThemeColor(name);
    return color.isValid() ? color : fallback;
}

static void PreparePainter(QPainter& painter)
{
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
}

static void PaintCard(QPainter& painter, const QRectF& rect)
{
    const QColor panel = ThemeOr("panel", QColor(17, 17, 17));
    const QColor border = ThemeOr("cardBorder", QColor(39, 39, 42));
    painter.setPen(QPen(border, 1));
    painter.setBrush(panel);
    const qreal radius = XThemeId() == QLatin1String("default") ? 0.0 : 12.0;
    painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
}

XLotteryOdds XLotteryComputeOdds(int winnerCount, int activeNodes)
{
    XLotteryOdds odds;
    odds.winnerCount = winnerCount;
    odds.activeNodes = activeNodes;
    odds.winnersUsed = 0;
    odds.probability = 0.0;
    odds.oneIn = 0;
    odds.valid = false;
    odds.oneInText = QStringLiteral("—");
    odds.percentText = QStringLiteral("—");

    if (activeNodes <= 0)
        return odds;

    int winners = winnerCount;
    if (winners < 0)
        winners = 0;
    if (winners > activeNodes)
        winners = activeNodes;
    odds.winnersUsed = winners;
    if (winners <= 0)
        return odds;

    odds.valid = true;
    odds.probability = double(winners) / double(activeNodes);
    if (!std::isfinite(odds.probability) || odds.probability < 0.0)
        odds.probability = 0.0;
    if (odds.probability > 1.0)
        odds.probability = 1.0;

    odds.oneIn = int(std::lround(double(activeNodes) / double(winners)));
    if (odds.oneIn < 1)
        odds.oneIn = 1;
    odds.oneInText = QStringLiteral("1 in %1").arg(odds.oneIn);

    const double pct = odds.probability * 100.0;
    if (std::fabs(pct - std::floor(pct + 0.5)) < 0.05)
        odds.percentText = QStringLiteral("%1%").arg(int(std::lround(pct)));
    else
        odds.percentText = QStringLiteral("%1%").arg(pct, 0, 'f', 1);
    return odds;
}

QVector<XLotteryDay> XLotteryBucketDays(const QVector<XLotteryWin>& wins, qint64 now, int days)
{
    QVector<XLotteryDay> out;
    if (days <= 0)
        return out;

    const QDate today = QDateTime::fromMSecsSinceEpoch(now * 1000, Qt::UTC).date();
    const QDate start = today.addDays(1 - days);
    out.resize(days);
    for (int i = 0; i < days; ++i) {
        out[i].dayStart = QDateTime(start.addDays(i), QTime(0, 0), Qt::UTC).toSecsSinceEpoch();
        out[i].wins = 0;
        out[i].amount = 0;
    }

    for (int i = 0; i < wins.size(); ++i) {
        const XLotteryWin& win = wins.at(i);
        if (win.time <= 0)
            continue;
        const QDate date = QDateTime::fromMSecsSinceEpoch(win.time * 1000, Qt::UTC).date();
        if (date < start || date > today)
            continue;
        const int index = start.daysTo(date);
        if (index < 0 || index >= days)
            continue;
        out[index].wins += 1;
        out[index].amount += win.amount;
    }
    return out;
}

QVector<XLotteryPoint> XLotteryCumulative(const QVector<XLotteryWin>& wins, bool matureOnly)
{
    QVector<XLotteryWin> ordered;
    ordered.reserve(wins.size());
    for (int i = 0; i < wins.size(); ++i) {
        if (matureOnly && !wins.at(i).mature)
            continue;
        if (wins.at(i).amount <= 0)
            continue;
        ordered.push_back(wins.at(i));
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const XLotteryWin& a, const XLotteryWin& b) {
        return a.time < b.time;
    });

    QVector<XLotteryPoint> series;
    series.reserve(ordered.size());
    qint64 total = 0;
    for (int i = 0; i < ordered.size(); ++i) {
        total += ordered.at(i).amount;
        XLotteryPoint point;
        point.time = ordered.at(i).time;
        point.cumulative = total;
        series.push_back(point);
    }
    return series;
}

int XLotteryDayWins(const QVector<XLotteryDay>& days)
{
    int wins = 0;
    for (int i = 0; i < days.size(); ++i)
        wins += days.at(i).wins;
    return wins;
}

qint64 XLotteryMatureTotal(const QVector<XLotteryWin>& wins)
{
    qint64 total = 0;
    for (int i = 0; i < wins.size(); ++i) {
        if (wins.at(i).mature && wins.at(i).amount > 0)
            total += wins.at(i).amount;
    }
    return total;
}

int XLotteryPulseElapsed(qint64 tipTime, qint64 now)
{
    if (tipTime <= 0 || now <= tipTime)
        return 0;
    const qint64 elapsed = now - tipTime;
    if (elapsed > 24 * 60 * 60)
        return 24 * 60 * 60;
    return int(elapsed);
}

double XLotteryPulseRatio(qint64 tipTime, qint64 now, int cadenceSeconds)
{
    if (cadenceSeconds <= 0)
        return 0.0;
    const int elapsed = XLotteryPulseElapsed(tipTime, now);
    if (elapsed <= 0)
        return 0.0;
    if (elapsed >= cadenceSeconds)
        return 1.0;
    return double(elapsed) / double(cadenceSeconds);
}

QString XLotteryFormatXfer(qint64 amount)
{
    return QStringLiteral("%1 XFER").arg(double(amount) / double(kXferCoin), 0, 'f', 2);
}

XLotteryOddsRing::XLotteryOddsRing(QWidget* parent)
    : QWidget(parent)
    , eligible(false)
{
    odds = XLotteryComputeOdds(0, 0);
    setMinimumSize(168, 168);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void XLotteryOddsRing::setOdds(const XLotteryOdds& next)
{
    if (odds.winnerCount == next.winnerCount && odds.activeNodes == next.activeNodes
        && odds.oneInText == next.oneInText && odds.percentText == next.percentText
        && odds.valid == next.valid)
        return;
    odds = next;
    update();
}

void XLotteryOddsRing::setParticipation(const QString& nextHandle, bool nextEligible)
{
    if (handle == nextHandle && eligible == nextEligible)
        return;
    handle = nextHandle;
    eligible = nextEligible;
    update();
}

QSize XLotteryOddsRing::sizeHint() const
{
    return QSize(188, 188);
}

QSize XLotteryOddsRing::minimumSizeHint() const
{
    return QSize(168, 168);
}

void XLotteryOddsRing::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PreparePainter(painter);
    PaintCard(painter, QRectF(rect()));

    const QColor accent = ThemeOr("accent", QColor(255, 255, 255));
    const QColor track = ThemeOr("borderSoft", QColor(51, 51, 51));
    const QColor text = ThemeOr("text", QColor(255, 255, 255));
    const QColor muted = ThemeOr("muted", QColor(161, 161, 170));
    const QColor ok = ThemeOr("strong", accent);

    const qreal side = qMin(width(), height()) - 28.0;
    const QRectF ring((width() - side) / 2.0, 10.0, side, side);
    const qreal stroke = qMax(8.0, side / 14.0);
    const QRectF arc = ring.adjusted(stroke / 2.0, stroke / 2.0, -stroke / 2.0, -stroke / 2.0);

    QPen trackPen(track, stroke, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(trackPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(arc);

    if (odds.valid && odds.probability > 0.0) {
        QPen fillPen(accent, stroke, Qt::SolidLine, Qt::RoundCap);
        painter.setPen(fillPen);
        const int span = int(std::lround(odds.probability * 360.0 * 16.0));
        painter.drawArc(arc, 90 * 16, -span);
    }

    painter.setPen(text);
    QFont readout = font();
    readout.setPixelSize(18);
    readout.setBold(true);
    painter.setFont(readout);
    painter.drawText(arc.adjusted(8, 18, -8, -28), Qt::AlignCenter, odds.oneInText);

    QFont sub = font();
    sub.setPixelSize(12);
    painter.setFont(sub);
    painter.setPen(muted);
    painter.drawText(arc.adjusted(8, 42, -8, -8), Qt::AlignHCenter | Qt::AlignTop, odds.percentText);

    QString state = handle;
    if (state.isEmpty())
        state = eligible ? QStringLiteral("In draw") : QStringLiteral("Not in draw");
    else if (!state.startsWith(QLatin1Char('@')))
        state.prepend(QLatin1Char('@'));
    if (!handle.isEmpty())
        state += eligible ? QStringLiteral(" · in draw") : QStringLiteral(" · sitting out");

    painter.setPen(eligible ? ok : muted);
    painter.drawText(QRectF(8, height() - 24, width() - 16, 18), Qt::AlignCenter, state);
}

XLotteryPulseBar::XLotteryPulseBar(QWidget* parent)
    : QWidget(parent)
    , timer(new QTimer(this))
    , tipTime(0)
    , nowOverride(0)
{
    timer->setInterval(1000);
    connect(timer, SIGNAL(timeout()), this, SLOT(onTick()));
    setMinimumHeight(28);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void XLotteryPulseBar::setTipTime(qint64 nextTip)
{
    if (tipTime == nextTip)
        return;
    tipTime = nextTip;
    update();
}

void XLotteryPulseBar::setNow(qint64 now)
{
    nowOverride = now;
    update();
}

bool XLotteryPulseBar::pulseActive() const
{
    return timer && timer->isActive();
}

QSize XLotteryPulseBar::sizeHint() const
{
    return QSize(320, 28);
}

QSize XLotteryPulseBar::minimumSizeHint() const
{
    return QSize(160, 28);
}

void XLotteryPulseBar::syncTimer()
{
    if (isVisible()) {
        if (!timer->isActive())
            timer->start();
    } else if (timer->isActive()) {
        timer->stop();
    }
}

void XLotteryPulseBar::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    syncTimer();
    update();
}

void XLotteryPulseBar::hideEvent(QHideEvent* event)
{
    timer->stop();
    QWidget::hideEvent(event);
}

void XLotteryPulseBar::onTick()
{
    if (!isVisible()) {
        timer->stop();
        return;
    }
    update();
}

void XLotteryPulseBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PreparePainter(painter);

    const qint64 now = nowOverride > 0 ? nowOverride : GetTime();
    const int elapsed = XLotteryPulseElapsed(tipTime, now);
    const double ratio = XLotteryPulseRatio(tipTime, now, kPulseCadence);

    const QColor track = ThemeOr("alt", QColor(22, 22, 22));
    const QColor accent = ThemeOr("accent", QColor(255, 255, 255));
    const QColor muted = ThemeOr("muted", QColor(161, 161, 170));
    const QColor text = ThemeOr("text", QColor(255, 255, 255));

    const QRectF bar(0.5, 8.5, width() - 78.0, 11.0);
    const qreal radius = XThemeId() == QLatin1String("default") ? 0.0 : 5.5;
    painter.setPen(Qt::NoPen);
    painter.setBrush(track);
    painter.drawRoundedRect(bar, radius, radius);

    if (ratio > 0.0) {
        QRectF fill = bar;
        fill.setWidth(qMax(radius * 2.0, bar.width() * ratio));
        painter.setBrush(accent);
        painter.drawRoundedRect(fill, radius, radius);
    }

    painter.setPen(elapsed >= kPulseCadence ? text : muted);
    QFont label = font();
    label.setPixelSize(11);
    painter.setFont(label);
    painter.drawText(QRectF(width() - 74, 0, 74, height()), Qt::AlignVCenter | Qt::AlignRight,
                     QStringLiteral("%1s / %2s").arg(elapsed).arg(kPulseCadence));
}

XLotteryWinTimeline::XLotteryWinTimeline(QWidget* parent)
    : QWidget(parent)
    , hover(-1)
{
    setMouseTracking(true);
    setMinimumHeight(148);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void XLotteryWinTimeline::setDays(const QVector<XLotteryDay>& next)
{
    if (days.size() == next.size()) {
        bool same = true;
        for (int i = 0; i < days.size(); ++i) {
            if (days.at(i).dayStart != next.at(i).dayStart || days.at(i).wins != next.at(i).wins
                || days.at(i).amount != next.at(i).amount) {
                same = false;
                break;
            }
        }
        if (same)
            return;
    }
    days = next;
    hover = -1;
    update();
}

QSize XLotteryWinTimeline::sizeHint() const
{
    return QSize(420, 160);
}

QSize XLotteryWinTimeline::minimumSizeHint() const
{
    return QSize(240, 148);
}

QRect XLotteryWinTimeline::plotRect() const
{
    return QRect(36, 16, qMax(10, width() - 48), qMax(10, height() - 44));
}

int XLotteryWinTimeline::dayAt(const QPoint& pos) const
{
    if (days.isEmpty())
        return -1;
    const QRect plot = plotRect();
    if (!plot.contains(pos))
        return -1;
    const int index = (pos.x() - plot.left()) * days.size() / plot.width();
    if (index < 0 || index >= days.size())
        return -1;
    return index;
}

void XLotteryWinTimeline::mouseMoveEvent(QMouseEvent* event)
{
    const int index = dayAt(event->pos());
    if (index != hover) {
        hover = index;
        update();
    }
    if (index < 0) {
        QToolTip::hideText();
        return;
    }
    const XLotteryDay& day = days.at(index);
    const QString date = QDateTime::fromMSecsSinceEpoch(day.dayStart * 1000, Qt::UTC).date().toString(QStringLiteral("yyyy-MM-dd"));
    const QString tip = QStringLiteral("%1\n%2 win%3\n%4")
                            .arg(date)
                            .arg(day.wins)
                            .arg(day.wins == 1 ? QString() : QStringLiteral("s"))
                            .arg(XLotteryFormatXfer(day.amount));
    QToolTip::showText(event->globalPos(), tip, this);
}

void XLotteryWinTimeline::leaveEvent(QEvent* event)
{
    hover = -1;
    QToolTip::hideText();
    update();
    QWidget::leaveEvent(event);
}

void XLotteryWinTimeline::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PreparePainter(painter);
    PaintCard(painter, QRectF(rect()));

    const QColor accent = ThemeOr("accent", QColor(255, 255, 255));
    const QColor muted = ThemeOr("muted", QColor(161, 161, 170));
    const QColor axis = ThemeOr("borderSoft", QColor(51, 51, 51));
    const QColor hoverFill = ThemeOr("strong", accent);
    const QRect plot = plotRect();

    painter.setPen(QPen(axis, 1));
    painter.drawLine(plot.bottomLeft(), plot.bottomRight());
    painter.drawLine(plot.bottomLeft(), plot.topLeft());

    int maxWins = 0;
    int totalWins = 0;
    for (int i = 0; i < days.size(); ++i) {
        maxWins = qMax(maxWins, days.at(i).wins);
        totalWins += days.at(i).wins;
    }

    QFont axisFont = font();
    axisFont.setPixelSize(10);
    painter.setFont(axisFont);
    painter.setPen(muted);
    painter.drawText(QRect(2, plot.top() - 2, 32, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(qMax(1, maxWins)));
    painter.drawText(QRect(2, plot.bottom() - 12, 32, 14), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("0"));

    if (days.isEmpty() || totalWins <= 0) {
        painter.setPen(muted);
        painter.drawText(plot, Qt::AlignCenter, QStringLiteral("No wins in the last 30 days"));
        return;
    }

    const qreal gap = 2.0;
    const qreal slot = qreal(plot.width()) / qreal(days.size());
    const qreal barW = qMax(2.0, slot - gap);
    const int scale = qMax(1, maxWins);
    for (int i = 0; i < days.size(); ++i) {
        const qreal h = plot.height() * (qreal(days.at(i).wins) / qreal(scale));
        const QRectF bar(plot.left() + i * slot + gap / 2.0, plot.bottom() - h, barW, h);
        painter.setPen(Qt::NoPen);
        painter.setBrush(i == hover ? hoverFill : accent);
        if (h > 0.0)
            painter.drawRoundedRect(bar, 2.0, 2.0);
    }

    painter.setPen(muted);
    const QString first = QDateTime::fromMSecsSinceEpoch(days.first().dayStart * 1000, Qt::UTC).date().toString(QStringLiteral("MMM d"));
    const QString last = QDateTime::fromMSecsSinceEpoch(days.last().dayStart * 1000, Qt::UTC).date().toString(QStringLiteral("MMM d"));
    painter.drawText(QRect(plot.left(), plot.bottom() + 4, plot.width() / 2, 16), Qt::AlignLeft | Qt::AlignVCenter, first);
    painter.drawText(QRect(plot.center().x(), plot.bottom() + 4, plot.width() / 2, 16), Qt::AlignRight | Qt::AlignVCenter, last);
}

XLotterySparkline::XLotterySparkline(QWidget* parent)
    : QWidget(parent)
{
    setMinimumHeight(120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void XLotterySparkline::setSeries(const QVector<XLotteryPoint>& next)
{
    if (series.size() == next.size()) {
        bool same = true;
        for (int i = 0; i < series.size(); ++i) {
            if (series.at(i).time != next.at(i).time || series.at(i).cumulative != next.at(i).cumulative) {
                same = false;
                break;
            }
        }
        if (same)
            return;
    }
    series = next;
    update();
}

QSize XLotterySparkline::sizeHint() const
{
    return QSize(420, 128);
}

QSize XLotterySparkline::minimumSizeHint() const
{
    return QSize(240, 120);
}

void XLotterySparkline::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PreparePainter(painter);
    PaintCard(painter, QRectF(rect()));

    const QColor accent = ThemeOr("accent", QColor(255, 255, 255));
    const QColor muted = ThemeOr("muted", QColor(161, 161, 170));
    const QRectF plot = QRectF(rect()).adjusted(14, 14, -14, -14);

    if (series.isEmpty()) {
        painter.setPen(muted);
        painter.drawText(plot, Qt::AlignCenter, QStringLiteral("No mature lottery XFER yet"));
        return;
    }

    qint64 maxValue = series.last().cumulative;
    if (maxValue <= 0)
        maxValue = 1;
    const qint64 t0 = series.first().time;
    const qint64 t1 = series.last().time;
    const qint64 span = qMax(qint64(1), t1 - t0);

    QPainterPath line;
    QPainterPath fill;
    for (int i = 0; i < series.size(); ++i) {
        const qreal x = series.size() == 1
            ? plot.center().x()
            : plot.left() + plot.width() * qreal(series.at(i).time - t0) / qreal(span);
        const qreal y = plot.bottom() - plot.height() * qreal(series.at(i).cumulative) / qreal(maxValue);
        if (i == 0) {
            line.moveTo(x, y);
            fill.moveTo(x, plot.bottom());
            fill.lineTo(x, y);
        } else {
            line.lineTo(x, y);
            fill.lineTo(x, y);
        }
    }
    fill.lineTo(series.size() == 1 ? plot.center().x() : plot.right(), plot.bottom());
    fill.closeSubpath();

    QLinearGradient gradient(plot.topLeft(), plot.bottomLeft());
    QColor top = accent;
    top.setAlpha(90);
    QColor bottom = accent;
    bottom.setAlpha(8);
    gradient.setColorAt(0.0, top);
    gradient.setColorAt(1.0, bottom);
    painter.setPen(Qt::NoPen);
    painter.setBrush(gradient);
    painter.drawPath(fill);

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(line);

    painter.setPen(muted);
    QFont label = font();
    label.setPixelSize(11);
    painter.setFont(label);
    painter.drawText(plot, Qt::AlignRight | Qt::AlignTop, XLotteryFormatXfer(series.last().cumulative));
}
