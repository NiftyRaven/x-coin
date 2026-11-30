// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "messagetablemodel.h"

#include "guiutil.h"

#include <QDateTime>
#include <QFont>
#include <QHash>
#include <QSet>

MessageTableModel::MessageTableModel(QObject* parent) :
    QAbstractTableModel(parent),
    clock([]() { return QDateTime::currentDateTimeUtc().toMSecsSinceEpoch() / 1000; }),
    nUnread(0)
{
}

void MessageTableModel::setClock(std::function<qint64()> _clock)
{
    clock = _clock;
    updateExpired();
}

int MessageTableModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : list.size();
}

int MessageTableModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QString MessageTableModel::statusText(MessageEntry::Status status)
{
    switch (status) {
    case MessageEntry::Read: return tr("Read");
    case MessageEntry::Unread: return tr("Unread");
    case MessageEntry::Expired: return tr("Expired");
    case MessageEntry::Spam: return tr("Spam");
    case MessageEntry::Hidden: return tr("Hidden");
    case MessageEntry::Orphaned: return tr("Orphaned");
    case MessageEntry::Error: break;
    }
    return tr("Error");
}

QString MessageTableModel::timeText(qint64 time)
{
    // The sender may choose any number for the expiry
    const QDateTime date = QDateTime::fromMSecsSinceEpoch(time < 253402300800LL ? time * 1000 : 0);
    if (time >= 253402300800LL || time < 0) // after the year 9999
        return QString::number(time);
    return GUIUtil::dateTimeStr(date);
}

QVariant MessageTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= list.size())
        return QVariant();

    const MessageEntry& message = list.at(index.row());
    const MessageEntry::Status status = message.statusAt(now());

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case Channel: return message.channel;
        case Received: return timeText(message.time);
        case Expires: return message.expires ? timeText(message.expires) : tr("Never");
        case Status: return statusText(status);
        case Message: return message.hash;
        }
        break;
    case SortRole:
        switch (index.column()) {
        case Channel: return message.channel;
        case Received: return message.time;
        case Expires: return message.expires ? message.expires : std::numeric_limits<qint64>::max();
        case Status: return statusText(status);
        case Message: return message.hash;
        }
        break;
    case Qt::FontRole: {
        QFont font;
        if (index.column() == Channel || index.column() == Message)
            font = GUIUtil::fixedPitchFont(); // 0 and O differ
        if (status == MessageEntry::Unread) {
            font.setBold(true);
            return font;
        }
        if (index.column() == Channel || index.column() == Message)
            return font;
        break;
    }
    case Qt::ToolTipRole:
        if (status == MessageEntry::Orphaned)
            return tr("The block of this message is no longer in the chain. The message may come back in another block.");
        return tr("Channel %1, block %2").arg(message.channel).arg(message.height);
    case Qt::AccessibleTextRole:
        if (index.column() == Channel)
            return tr("%1 message on channel %2").arg(statusText(status), message.channel);
        break;
    case IdRole:
        return message.id();
    case StatusRole:
        return (int)status;
    }

    return QVariant();
}

QVariant MessageTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal)
        return QVariant();

    if (role == Qt::DisplayRole) {
        switch (section) {
        case Channel: return tr("Channel");
        case Received: return tr("Received");
        case Expires: return tr("Expires");
        case Status: return tr("Status");
        case Message: return tr("Message");
        }
    } else if (role == Qt::ToolTipRole) {
        switch (section) {
        case Channel: return tr("The token whose holder sent the message");
        case Received: return tr("The time of the block that contains the message");
        case Expires: return tr("When the sender wants the message to be taken for outdated");
        case Status: return tr("Whether you have read the message, and whether it is still valid");
        case Message: return tr("IPFS hash or transaction ID. The message itself is not on the chain.");
        }
    } else if (role == Qt::TextAlignmentRole) {
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    }
    return QVariant();
}

int MessageTableModel::rowOf(const QString& id) const
{
    for (int row = 0; row < list.size(); row++) {
        if (list.at(row).id() == id)
            return row;
    }
    return -1;
}

void MessageTableModel::setMessages(const QList<MessageEntry>& messages)
{
    QHash<QString, int> indexOf;
    for (int i = 0; i < messages.size(); i++)
        indexOf.insert(messages.at(i).id(), i);

    QSet<QString> known;
    for (int row = list.size() - 1; row >= 0; row--) {
        const QString id = list.at(row).id();
        const auto it = indexOf.constFind(id);
        if (it == indexOf.constEnd()) {
            beginRemoveRows(QModelIndex(), row, row);
            list.removeAt(row);
            shown.removeAt(row);
            endRemoveRows();
        } else {
            known.insert(id);
            const MessageEntry& message = messages.at(it.value());
            const MessageEntry& old = list.at(row);
            if (old.status != message.status || old.time != message.time || old.height != message.height || old.expires != message.expires || old.hash != message.hash) {
                list[row] = message;
                shown[row] = message.statusAt(now());
                Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
            }
        }
    }

    QList<MessageEntry> added;
    for (const MessageEntry& message : messages) {
        if (!known.contains(message.id()))
            added.append(message);
    }
    if (!added.isEmpty()) {
        beginInsertRows(QModelIndex(), list.size(), list.size() + added.size() - 1);
        for (const MessageEntry& message : added) {
            list.append(message);
            shown.append(message.statusAt(now()));
        }
        endInsertRows();
    }

    checkUnread();
}

void MessageTableModel::updateExpired()
{
    for (int row = 0; row < list.size(); row++) {
        const MessageEntry::Status status = list.at(row).statusAt(now());
        if (shown.at(row) != status) {
            shown[row] = status;
            Q_EMIT dataChanged(index(row, 0), index(row, ColumnCount - 1));
        }
    }
    checkUnread();
}

int MessageTableModel::unreadCount() const
{
    int count = 0;
    for (const MessageEntry& message : list)
        count += message.statusAt(now()) == MessageEntry::Unread;
    return count;
}

QMap<QString, int> MessageTableModel::unreadByChannel() const
{
    QMap<QString, int> map;
    for (const MessageEntry& message : list) {
        if (message.statusAt(now()) == MessageEntry::Unread)
            map[message.channel]++;
    }
    return map;
}

QStringList MessageTableModel::channels() const
{
    QSet<QString> set;
    for (const MessageEntry& message : list)
        set.insert(message.channel);
    QStringList names = set.values();
    names.sort();
    return names;
}

void MessageTableModel::checkUnread()
{
    const int count = unreadCount();
    if (count != nUnread) {
        nUnread = count;
        Q_EMIT unreadCountChanged(count);
    }
}

MessageFilterProxy::MessageFilterProxy(QObject* parent) :
    QSortFilterProxyModel(parent),
    filter(Inbox)
{
    setSortRole(MessageTableModel::SortRole);
    setDynamicSortFilter(true);
}

void MessageFilterProxy::setFilter(Filter _filter)
{
    filter = _filter;
    invalidateFilter();
}

void MessageFilterProxy::setChannel(const QString& _channel)
{
    channel = _channel;
    invalidateFilter();
}

void MessageFilterProxy::setText(const QString& _text)
{
    text = _text.trimmed();
    invalidateFilter();
}

bool MessageFilterProxy::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    const MessageTableModel* model = static_cast<const MessageTableModel*>(sourceModel());
    if (parent.isValid())
        return false;

    const MessageEntry& message = model->message(row);
    const MessageEntry::Status status = message.statusAt(model->now());
    const bool fHidden = status == MessageEntry::Hidden || status == MessageEntry::Spam;

    switch (filter) {
    case Inbox: if (fHidden) return false; break;
    case Unread: if (status != MessageEntry::Unread) return false; break;
    case Read: if (status != MessageEntry::Read) return false; break;
    case Expired: if (status != MessageEntry::Expired) return false; break;
    case Orphaned: if (status != MessageEntry::Orphaned) return false; break;
    case Hidden: if (!fHidden) return false; break;
    }

    if (!channel.isEmpty() && message.channel != channel)
        return false;

    return text.isEmpty() || message.channel.contains(text, Qt::CaseInsensitive) || message.hash.contains(text, Qt::CaseInsensitive) || message.txid.contains(text, Qt::CaseInsensitive);
}
