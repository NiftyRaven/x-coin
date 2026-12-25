// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetviewtests.h"

#include "qt/assetfilterproxy.h"
#include "qt/assettablemodel.h"
#include "qt/platformstyle.h"
#include "qt/ravengui.h"
#include "qt/ravenunits.h"
#include "qt/transactiontablemodel.h"
#include "qt/transactionview.h"

#include "amount.h"

#include <memory>

#include <QLabel>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStringList>

void AssetViewTests::hiddenAssetsTest()
{
    // The list of hidden assets lives in the settings (upstream #432)
    const QVariant saved = QSettings().value("hiddenAssets");
    AssetFilterProxy::saveHiddenNames(QStringList());
    QCOMPARE(AssetFilterProxy::loadHiddenNames(), QStringList());
    QCOMPARE(AssetFilterProxy::setNameHidden("SPAM", true), QStringList({"SPAM"}));
    QCOMPARE(AssetFilterProxy::setNameHidden("ADS", true), QStringList({"ADS", "SPAM"}));
    QCOMPARE(AssetFilterProxy::setNameHidden("SPAM", true), QStringList({"ADS", "SPAM"})); // once
    QCOMPARE(AssetFilterProxy::loadHiddenNames(), QStringList({"ADS", "SPAM"}));

    // The filter leaves them out unless asked to show them
    QStandardItemModel rows;
    for (const char* name : {"GOLD", "SPAM", "ADS", "SILVER"}) {
        QStandardItem* item = new QStandardItem(name);
        item->setData(QString(name), AssetTableModel::AssetNameRole);
        rows.appendRow(item);
    }
    AssetFilterProxy filter;
    filter.setSourceModel(&rows);
    QCOMPARE(filter.rowCount(), 4);
    filter.setHiddenNames(AssetFilterProxy::loadHiddenNames());
    QCOMPARE(filter.rowCount(), 2);
    QCOMPARE(filter.index(0, 0).data(AssetTableModel::AssetNameRole).toString(), QString("GOLD"));
    filter.setShowHidden(true);
    QVERIFY(filter.isShowingHidden());
    QCOMPARE(filter.rowCount(), 4);
    filter.setShowHidden(false);
    filter.setAssetNamePrefix("S");
    QCOMPARE(filter.rowCount(), 1); // SILVER: SPAM stays hidden
    filter.setAssetNamePrefix("");

    // Shown again
    filter.setHiddenNames(AssetFilterProxy::setNameHidden("SPAM", false));
    QCOMPARE(filter.rowCount(), 3);
    QCOMPARE(AssetFilterProxy::setNameHidden("ADS", false), QStringList());
    QVERIFY(!QSettings().contains("hiddenAssets"));

    if (saved.isValid())
        QSettings().setValue("hiddenAssets", saved);
}

void AssetViewTests::filteredTotalTest()
{
    // The rows a filter leaves add up per coin and per asset, each asset with its decimals (upstream #1100)
    QStandardItemModel rows;
    const auto add = [&rows](qint64 amount, const QString& name, bool fAsset, int units) {
        QStandardItem* item = new QStandardItem();
        item->setData(amount, TransactionTableModel::AmountRole);
        item->setData(name, TransactionTableModel::AssetNameRole);
        item->setData(fAsset, TransactionTableModel::IsAssetRole);
        item->setData(units, TransactionTableModel::AssetUnitsRole);
        rows.appendRow(item);
    };
    add(5 * COIN, "XFER", false, 8);
    add(-COIN / 2, "XFER", false, 8);
    add(20 * COIN, "GOLD", true, 0);
    add(-5 * COIN, "GOLD", true, 0);
    add(COIN / 4, "SILVER", true, 2);

    TransactionView::Totals totals = TransactionView::computeTotals(&rows);
    QCOMPARE(totals.nRows, 5);
    QCOMPARE(totals.nCoins, CAmount(4 * COIN + COIN / 2));
    QCOMPARE(totals.assets.size(), size_t(2));
    QCOMPARE(totals.assets["GOLD"].first, CAmount(15 * COIN));
    QCOMPARE(totals.assets["GOLD"].second, 0);
    QCOMPARE(totals.assets["SILVER"].first, CAmount(COIN / 4));
    QCOMPARE(TransactionView::formatTotals(totals, RavenUnits::RVN).remove(QChar(0x2009)),
             QString("5 transactions shown, total: 4.50000000 XFER, 15 GOLD, 0.25 SILVER"));
    QCOMPARE(TransactionView::formatTotals(totals, RavenUnits::RVN, 1).remove(QChar(0x2009)),
             QString("5 transactions shown, total: 4.50000000 XFER, 15 GOLD and 1 more asset"));

    // A filter that shows nothing adds up to nothing
    QSortFilterProxyModel none;
    none.setSourceModel(&rows);
    none.setFilterRegExp("^never$");
    totals = TransactionView::computeTotals(&none);
    QCOMPARE(totals.nRows, 0);
    QCOMPARE(TransactionView::formatTotals(totals, RavenUnits::RVN).remove(QChar(0x2009)), QString("0 transactions shown, total: 0.00000000 XFER"));
    QCOMPARE(TransactionView::computeTotals(nullptr).nRows, 0);

    // The label is under the list
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    TransactionView view(platformStyle.get());
    QVERIFY(view.findChild<QLabel*>("totalLabel"));
}

void AssetViewTests::incomingNotificationTest()
{
    // Received assets have a notification of their own, and hidden ones none
    const int unit = RavenUnits::RVN;
    QString title, text;
    QVERIFY(RavenGUI::incomingNotification("today", unit, 5 * COIN, "Received with", "addr", "", "XFER", QStringList(), title, text));
    QCOMPARE(title, QString("Received"));
    QVERIFY(!text.contains("Asset:"));
    QVERIFY(text.contains("XFER"));
    QVERIFY(text.contains("Address: addr"));

    QVERIFY(RavenGUI::incomingNotification("today", unit, 3 * COIN, "Received with", "addr", "Savings", "GOLD/BAR", QStringList() << "SPAM", title, text));
    QCOMPARE(title, QString("Incoming asset: GOLD/BAR"));
    QVERIFY(text.contains("Asset: GOLD/BAR\n"));
    QVERIFY(text.contains("GOLD/BAR\n"));
    QVERIFY(text.contains("Label: Savings\n"));
    QVERIFY(!text.contains("Address:"));

    QVERIFY(RavenGUI::incomingNotification("today", unit, -2 * COIN, "Sent to", "addr", "", "GOLD/BAR", QStringList(), title, text));
    QCOMPARE(title, QString("Sent asset: GOLD/BAR"));

    // A lottery payout keeps its own title
    QVERIFY(RavenGUI::incomingNotification("today", unit, 1250 * COIN, "Lottery win", "", "", "XFER", QStringList(), title, text));
    QCOMPARE(title, QString("Lottery win"));

    // Hidden: nothing when it comes in, but what this wallet sends is still told
    QVERIFY(!RavenGUI::incomingNotification("today", unit, COIN, "Received with", "addr", "", "SPAM", QStringList() << "SPAM", title, text));
    QVERIFY(RavenGUI::incomingNotification("today", unit, -COIN, "Sent to", "addr", "", "SPAM", QStringList() << "SPAM", title, text));
    QCOMPARE(title, QString("Sent asset: SPAM"));
}
