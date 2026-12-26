// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "channeltablemodel.h"

#include "guiutil.h"

#include <QFont>

ChannelTableModel::ChannelTableModel(QObject* parent) :
    QAbstractTableModel(parent),
    notifyMode(NotifyAll)
{
}

int ChannelTableModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : list.size();
}

int ChannelTableModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant ChannelTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= list.size())
        return QVariant();

    const ChannelEntry& channel = list.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Name: return channel.name;
        case Kind: return isMessageChannel(channel.name) ? tr("Message channel") : tr("Owner token");
        case Subscribed: return channel.fSubscribed ? tr("Yes") : tr("No");
        case Owned: return channel.fOwned ? tr("Yes") : tr("No");
        case Unread: return channel.unread ? QString::number(channel.unread) : QString();
        case Notify:
            if (!channel.fSubscribed)
                return QString();
            return notifies(channel.name) ? tr("Yes") : tr("No");
        }
        break;
    case SortRole:
        switch (index.column()) {
        case Name: return channel.name;
        case Kind: return isMessageChannel(channel.name);
        case Subscribed: return !channel.fSubscribed;
        case Owned: return !channel.fOwned;
        case Unread: return -channel.unread;
        case Notify: return !(channel.fSubscribed && notifies(channel.name));
        }
        break;
    case Qt::CheckStateRole:
        if (index.column() == Notify && channel.fSubscribed && notifyMode == NotifyChosen)
            return setNotified.contains(channel.name) ? Qt::Checked : Qt::Unchecked;
        break;
    case Qt::FontRole:
        if (index.column() == Name) {
            QFont font = GUIUtil::fixedPitchFont(); // 0 and O differ
            font.setBold(channel.unread > 0);
            return font;
        }
        break;
    case Qt::AccessibleTextRole:
        if (index.column() == Name) {
            return tr("Channel %1, %2, %3").arg(channel.name, channel.fSubscribed ? tr("subscribed") : tr("not subscribed"),
                channel.fOwned ? tr("you can send") : tr("you can't send"));
        }
        break;
    case Qt::ToolTipRole:
        if (index.column() == Owned)
            return channel.fOwned ? tr("The token of this channel is in this wallet") : tr("Only the holder of the token %1 can send").arg(channel.name);
        break;
    case NameRole: return channel.name;
    case SubscribedRole: return channel.fSubscribed;
    case OwnedRole: return channel.fOwned;
    }
    return QVariant();
}

bool ChannelTableModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!index.isValid() || index.column() != Notify || role != Qt::CheckStateRole)
        return false;

    const ChannelEntry& channel = list.at(index.row());
    if (!channel.fSubscribed || notifyMode != NotifyChosen)
        return false;

    if (value.toInt() == Qt::Checked)
        setNotified.insert(channel.name);
    else
        setNotified.remove(channel.name);
    Q_EMIT dataChanged(index, index);
    Q_EMIT notifyChanged();
    return true;
}

Qt::ItemFlags ChannelTableModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags flags = QAbstractTableModel::flags(index);
    if (index.isValid() && index.column() == Notify && notifyMode == NotifyChosen && list.at(index.row()).fSubscribed)
        flags |= Qt::ItemIsUserCheckable;
    return flags;
}

QVariant ChannelTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return QVariant();

    if (role == Qt::DisplayRole) {
        switch (section) {
        case Name: return tr("Channel");
        case Kind: return tr("Kind");
        case Subscribed: return tr("Subscribed");
        case Owned: return tr("You can send");
        case Unread: return tr("Unread");
        case Notify: return tr("Notify");
        }
    } else if (role == Qt::TextAlignmentRole) {
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return QVariant();
}

int ChannelTableModel::rowOf(const QString& name) const
{
    for (int row = 0; row < list.size(); row++) {
        if (list.at(row).name == name)
            return row;
    }
    return -1;
}

void ChannelTableModel::setChannels(const QStringList& subscribed, const QStringList& owned, const QStringList& available)
{
    QMap<QString, ChannelEntry> map; // sorted
    for (const QString& name : available)
        map[name].name = name;
    for (const QString& name : subscribed) {
        map[name].name = name;
        map[name].fSubscribed = true;
    }
    for (const QString& name : owned) {
        map[name].name = name;
        map[name].fOwned = true;
    }
    for (auto it = map.begin(); it != map.end(); ++it)
        it.value().unread = mapUnread.value(it.key());

    setList(map.values());
}

void ChannelTableModel::setList(const QList<ChannelEntry>& entries)
{
    // Both lists are sorted: go through them side by side, so that rows that stay keep their selection
    int row = 0;
    for (const ChannelEntry& entry : entries) {
        while (row < list.size() && list.at(row).name < entry.name) {
            beginRemoveRows(QModelIndex(), row, row);
            list.removeAt(row);
            endRemoveRows();
        }
        if (row < list.size() && list.at(row).name == entry.name) {
            if (!(list.at(row) == entry)) {
                list[row] = entry;
                Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
            }
        } else {
            beginInsertRows(QModelIndex(), row, row);
            list.insert(row, entry);
            endInsertRows();
        }
        row++;
    }
    if (row < list.size()) {
        beginRemoveRows(QModelIndex(), row, list.size() - 1);
        while (list.size() > row)
            list.removeLast();
        endRemoveRows();
    }
}

void ChannelTableModel::setUnread(const QMap<QString, int>& unread)
{
    mapUnread = unread;
    for (int row = 0; row < list.size(); row++) {
        const int count = unread.value(list.at(row).name);
        if (list.at(row).unread != count) {
            list[row].unread = count;
            Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
        }
    }
}

void ChannelTableModel::setNotify(const QSet<QString>& channels)
{
    setNotified = channels;
    if (!list.isEmpty())
        Q_EMIT dataChanged(index(0, Notify), index(list.size() - 1, Notify));
}

bool ChannelTableModel::notifies(const QString& name) const
{
    return notifyMode == NotifyAll || (notifyMode == NotifyChosen && setNotified.contains(name));
}

void ChannelTableModel::setNotifyMode(NotifyMode mode)
{
    notifyMode = mode;
    if (!list.isEmpty())
        Q_EMIT dataChanged(index(0, Notify), index(list.size() - 1, Notify));
}

ChannelFilterProxy::ChannelFilterProxy(QObject* parent) :
    QSortFilterProxyModel(parent),
    filter(All)
{
    setSortRole(ChannelTableModel::SortRole);
    setDynamicSortFilter(true);
}

void ChannelFilterProxy::setFilter(Filter _filter)
{
    filter = _filter;
    invalidateFilter();
}

void ChannelFilterProxy::setText(const QString& _text)
{
    text = _text.trimmed();
    invalidateFilter();
}

bool ChannelFilterProxy::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    if (parent.isValid())
        return false;

    const ChannelEntry& channel = static_cast<const ChannelTableModel*>(sourceModel())->channel(row);
    switch (filter) {
    case All: break;
    case Subscribed: if (!channel.fSubscribed) return false; break;
    case Owned: if (!channel.fOwned) return false; break;
    case Available: if (channel.fSubscribed || channel.fOwned) return false; break;
    }
    return text.isEmpty() || channel.name.contains(text, Qt::CaseInsensitive);
}
