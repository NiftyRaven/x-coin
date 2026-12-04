// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
#include "assetfilterproxy.h"
#include "assettablemodel.h"

#include <QSettings>


AssetFilterProxy::AssetFilterProxy(QObject *parent) :
        QSortFilterProxyModel(parent),
        assetNamePrefix(),
        assetNameContains()
{
}

bool AssetFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);
    QString assetName = index.data(AssetTableModel::AssetNameRole).toString();

    // Names the user hid (upstream #432), under any name filter
    if (!fShowHidden && hiddenNames.contains(assetName))
        return false;

    if(assetNameContains.isEmpty()) {
        if(!assetName.startsWith(assetNamePrefix, Qt::CaseInsensitive))
            return false;

        return true;
    }
    if(!assetName.contains(assetNameContains, Qt::CaseInsensitive))
        return false;

    return true;
}

void AssetFilterProxy::setHiddenNames(const QStringList &names)
{
    hiddenNames = QSet<QString>::fromList(names);
    invalidateFilter();
}

void AssetFilterProxy::setShowHidden(bool fShow)
{
    fShowHidden = fShow;
    invalidateFilter();
}

QStringList AssetFilterProxy::loadHiddenNames()
{
    QSettings settings;
    return settings.value("hiddenAssets").toStringList();
}

void AssetFilterProxy::saveHiddenNames(const QStringList &names)
{
    QSettings settings;
    if (names.isEmpty())
        settings.remove("hiddenAssets");
    else
        settings.setValue("hiddenAssets", names);
}

QStringList AssetFilterProxy::setNameHidden(const QString &name, bool fHide)
{
    QStringList names = loadHiddenNames();
    names.removeAll(name);
    if (fHide)
        names.append(name);
    names.sort();
    saveHiddenNames(names);
    return names;
}

void AssetFilterProxy::setAssetNamePrefix(const QString &_assetNamePrefix)
{
    this->assetNamePrefix = _assetNamePrefix;
    invalidateFilter();
}

void AssetFilterProxy::setAssetNameContains(const QString &_assetNameContains)
{
    this->assetNameContains = _assetNameContains;
    invalidateFilter();
}
