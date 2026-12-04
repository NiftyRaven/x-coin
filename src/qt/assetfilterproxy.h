// Copyright (c) 2017-2019 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVENCOIN_ASSETFILTERPROXY_H
#define RAVENCOIN_ASSETFILTERPROXY_H

#include <QSet>
#include <QSortFilterProxyModel>
#include <QStringList>

class AssetFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit AssetFilterProxy(QObject *parent = 0);

    void setAssetNamePrefix(const QString &assetNamePrefix);
    void setAssetNameContains(const QString &assetNameContains);
    /** Names the user hid (upstream #432): left out unless showHidden */
    void setHiddenNames(const QStringList &names);
    void setShowHidden(bool fShow);

public:
    bool isShowingHidden() const { return fShowHidden; }

    /** The list of hidden assets, kept in the settings ("hiddenAssets") */
    static QStringList loadHiddenNames();
    static void saveHiddenNames(const QStringList &names);
    /** Hides or shows one name again; returns the new list */
    static QStringList setNameHidden(const QString &name, bool fHide);

protected:
    bool filterAcceptsRow(int source_row, const QModelIndex & source_parent) const;

private:
    QString assetNamePrefix;
    QString assetNameContains;
    QSet<QString> hiddenNames;
    bool fShowHidden = false;
};


#endif //RAVENCOIN_ASSETFILTERPROXY_H
