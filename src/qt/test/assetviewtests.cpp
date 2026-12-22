// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetviewtests.h"

#include "qt/assetfilterproxy.h"
#include "qt/assettablemodel.h"

#include <QSettings>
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
