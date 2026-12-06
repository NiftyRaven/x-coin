// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "xidentity.h"

#include "assettablemodel.h"

#include <QModelIndex>
#include "assets/xaccount.h"
#include "walletmodel.h"
#include "xsession.h"

QString ClaimedHandle(WalletModel* model)
{
    if (!model || !model->getAssetTableModel() || !xsession::HasValidSession())
        return QString();
    const std::string handle = xsession::SignedInHandle();
    if (handle.empty())
        return QString();
    std::string root;
    std::string err;
    if (!MapXHandleToRootName(handle, root, err) || root.empty())
        return QString();
    const QString rootName = QString::fromStdString(root);
    const QString ownerName = rootName + QLatin1Char('!');
    AssetTableModel* assets = model->getAssetTableModel();
    const int rows = assets->rowCount(QModelIndex());
    for (int r = 0; r < rows; ++r) {
        const QString name = assets->index(r, 0).data(AssetTableModel::AssetNameRole).toString();
        if (name == rootName || name == ownerName)
            return QString::fromStdString(handle);
    }
    return QString();
}
