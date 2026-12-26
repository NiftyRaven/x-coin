// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetpage.h"

#include "guiconstants.h"
#include "platformstyle.h"
#include "xtheme.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>

AssetStatusBanner::AssetStatusBanner(QWidget* parent) :
    QFrame(parent)
{
    setObjectName("assetStatusBanner");
    setFrameShape(QFrame::StyledPanel);

    icon = new QLabel(this);
    label = new QLabel(this);
    label->setObjectName("assetStatusText");
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->addWidget(icon, 0, Qt::AlignTop);
    layout->addWidget(label, 1);

    hide();
}

void AssetStatusBanner::setStatus(const AssetFeatureStatus& status)
{
    const bool fWarning = !status.usable();
    const int nSize = style()->pixelMetric(QStyle::PM_SmallIconSize);
    icon->setPixmap(style()->standardIcon(fWarning ? QStyle::SP_MessageBoxWarning : QStyle::SP_MessageBoxInformation).pixmap(nSize, nSize));
    label->setText(status.text);
    label->setAccessibleName(fWarning ? tr("Warning") : tr("Information"));
    label->setAccessibleDescription(status.text);
    setVisible(!status.text.isEmpty());
}

QString AssetStatusBanner::text() const
{
    return label->text();
}

AssetTableView::AssetTableView(QWidget* parent) :
    QTableView(parent)
{
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setAlternatingRowColors(true);
    setSortingEnabled(true);
    setShowGrid(false);
    setWordWrap(false);
    setTabKeyNavigation(false); // the tab key goes on to the next widget
    setContextMenuPolicy(Qt::CustomContextMenu);
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 10);
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setStretchLastSection(true);
}

void AssetTableView::setEmptyText(const QString& text)
{
    strEmptyText = text;
    setAccessibleDescription(text);
    viewport()->update();
}

QString AssetTableView::shownEmptyText() const
{
    return model() && model()->rowCount() > 0 ? QString() : strEmptyText;
}

void AssetTableView::paintEvent(QPaintEvent* event)
{
    QTableView::paintEvent(event);

    const QString text = shownEmptyText();
    if (text.isEmpty())
        return;

    QPainter painter(viewport());
    painter.setPen(XThemeColor("muted")); // readable in every X Coin theme
    const int nMargin = fontMetrics().height();
    painter.drawText(viewport()->rect().adjusted(nMargin, nMargin, -nMargin, -nMargin), Qt::AlignCenter | Qt::TextWordWrap, text);
}

void AssetTableView::keyPressEvent(QKeyEvent* event)
{
    const QModelIndex before = currentIndex();
    QTableView::keyPressEvent(event);
    if (currentIndex().isValid() && (currentIndex().row() != before.row() || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space))
        Q_EMIT userSelected(currentIndex());
}

void AssetTableView::mouseReleaseEvent(QMouseEvent* event)
{
    QTableView::mouseReleaseEvent(event);
    const QModelIndex index = indexAt(event->pos());
    if (event->button() == Qt::LeftButton && index.isValid())
        Q_EMIT userSelected(index);
}

AssetPage::AssetPage(const PlatformStyle* _platformStyle, const QString& title, const QString& explanation, QWidget* parent) :
    QWidget(parent),
    platformStyle(_platformStyle)
{
    QFrame* frame = new QFrame(this);
    frame->setObjectName("assetPageFrame");
    frame->setStyleSheet(QString("#assetPageFrame {background-color: %1; border: none;}").arg(platformStyle->WidgetBackGroundColor().name()));

    QLabel* labelTitle = new QLabel(title, frame);
    QFont titleFont = font();
    if (titleFont.pointSizeF() > 0)
        titleFont.setPointSizeF(titleFont.pointSizeF() * 1.4);
    else
        titleFont.setPixelSize(titleFont.pixelSize() * 1.4);
    labelTitle->setFont(titleFont);
    labelTitle->setStyleSheet(STRING_LABEL_COLOR);

    QLabel* labelExplanation = new QLabel(explanation, frame);
    labelExplanation->setWordWrap(true);

    statusBanner = new AssetStatusBanner(frame);
    tabWidget = new QTabWidget(frame);
    tabWidget->setDocumentMode(true);

    QVBoxLayout* frameLayout = new QVBoxLayout(frame);
    frameLayout->addWidget(labelTitle);
    frameLayout->addWidget(labelExplanation);
    frameLayout->addWidget(statusBanner);
    headerLayout = new QVBoxLayout();
    frameLayout->addLayout(headerLayout);
    frameLayout->addWidget(tabWidget, 1);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->addWidget(frame);

    setAccessibleName(title);
}

void AssetPage::addTab(QWidget* widget, const QString& title, bool fScrollable)
{
    if (fScrollable) {
        QScrollArea* area = new QScrollArea(tabWidget);
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setWidget(widget);
        // The colour of the page, not the one of the window
        area->viewport()->setAutoFillBackground(false);
        widget->setAutoFillBackground(false);
        tabWidget->addTab(area, title);
    } else {
        tabWidget->addTab(widget, title);
    }
}

void AssetPage::addHeader(QWidget* widget)
{
    headerLayout->addWidget(widget);
}

void AssetPage::addHeader(QLayout* layout)
{
    headerLayout->addLayout(layout);
}

void AssetPage::setFeatureStatus(const AssetFeatureStatus& _status)
{
    status = _status;
    statusBanner->setStatus(status);
    tabWidget->setEnabled(status.usable());
}
