// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "assetlistmodel.h"

#include "guiutil.h"

AssetListModel::AssetListModel(const QStringList& _headers, const QList<int>& _numbers, QObject* parent) :
    QAbstractTableModel(parent),
    headers(_headers),
    numbers(_numbers)
{
}

int AssetListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : rows.size();
}

int AssetListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : headers.size();
}

QVariant AssetListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= rows.size())
        return QVariant();

    const AssetListRow& entry = rows[index.row()];
    const int column = index.column();
    const bool fNumber = numbers.contains(column);
    switch (role) {
    case Qt::DisplayRole:
        return column < entry.texts.size() ? entry.texts[column] : QString();
    case Qt::AccessibleTextRole:
        return headers[column] + ": " + (column < entry.texts.size() ? entry.texts[column] : QString());
    case Qt::ToolTipRole:
        return entry.toolTip.isEmpty() ? QVariant() : entry.toolTip;
    case Qt::TextAlignmentRole:
        return QVariant(int(Qt::AlignVCenter | (fNumber ? Qt::AlignRight : Qt::AlignLeft)));
    case Qt::FontRole:
        return fNumber ? QVariant(GUIUtil::fixedPitchFont()) : QVariant();
    case IdRole:
        return entry.id;
    case SortRole:
        if (column < entry.keys.size() && entry.keys[column].isValid())
            return entry.keys[column];
        return column < entry.texts.size() ? entry.texts[column] : QString();
    default:
        return QVariant();
    }
}

QVariant AssetListModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || section < 0 || section >= headers.size())
        return QVariant();
    if (role == Qt::DisplayRole)
        return headers[section];
    if (role == Qt::TextAlignmentRole)
        return QVariant(int(Qt::AlignVCenter | (numbers.contains(section) ? Qt::AlignRight : Qt::AlignLeft)));
    return QVariant();
}

void AssetListModel::setRows(const QList<AssetListRow>& _rows)
{
    bool fSame = rows.size() == _rows.size();
    for (int i = 0; fSame && i < rows.size(); i++)
        fSame = rows[i].id == _rows[i].id;

    if (fSame) {
        rows = _rows;
        if (!rows.isEmpty())
            Q_EMIT dataChanged(index(0, 0), index(rows.size() - 1, headers.size() - 1));
    } else {
        beginResetModel();
        rows = _rows;
        endResetModel();
    }
}

int AssetListModel::rowOf(const QString& id) const
{
    for (int i = 0; i < rows.size(); i++) {
        if (rows[i].id == id)
            return i;
    }
    return -1;
}

AssetListProxy::AssetListProxy(QObject* parent) :
    QSortFilterProxyModel(parent)
{
    setSortRole(AssetListModel::SortRole);
    setDynamicSortFilter(true);
}

void AssetListProxy::setText(const QString& _text)
{
    text = _text.trimmed();
    invalidateFilter();
}

bool AssetListProxy::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    if (text.isEmpty())
        return true;
    for (int column = 0; column < sourceModel()->columnCount(parent); column++) {
        if (sourceModel()->index(row, column, parent).data().toString().contains(text, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

bool AssetListProxy::lessThan(const QModelIndex& left, const QModelIndex& right) const
{
    const QVariant a = left.data(AssetListModel::SortRole);
    const QVariant b = right.data(AssetListModel::SortRole);
    // As a double, large amounts would be equal
    if (a.type() == QVariant::LongLong && b.type() == QVariant::LongLong)
        return a.toLongLong() < b.toLongLong();
    if (a.type() == QVariant::String && b.type() == QVariant::String)
        return QString::compare(a.toString(), b.toString(), Qt::CaseInsensitive) < 0;
    return QSortFilterProxyModel::lessThan(left, right);
}
