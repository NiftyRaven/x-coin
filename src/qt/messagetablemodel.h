// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_MESSAGETABLEMODEL_H
#define RAVEN_QT_MESSAGETABLEMODEL_H

#include "messagingbackend.h"

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>

#include <functional>

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

/** The stored messages. */
class MessageTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum ColumnIndex {
        Channel,
        Received,
        Expires,
        Status,
        Message,
        ColumnCount
    };

    enum RoleIndex {
        SortRole = Qt::UserRole, //!< value to sort a column by
        IdRole,                  //!< MessageEntry::id()
        StatusRole               //!< MessageEntry::Status, with what has expired
    };

    explicit MessageTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /** Take over a list of messages. Rows that stay keep their index, so that selections stay too. */
    void setMessages(const QList<MessageEntry>& messages);
    const MessageEntry& message(int row) const { return list.at(row); }
    int rowOf(const QString& id) const;

    /** Messages that are unread and haven't expired */
    int unreadCount() const;
    QMap<QString, int> unreadByChannel() const;
    QStringList channels() const;

    static QString statusText(MessageEntry::Status status);
    static QString timeText(qint64 time);
    qint64 now() const { return clock(); }
    /** The time can be replaced for tests */
    void setClock(std::function<qint64()> clock);

public Q_SLOTS:
    /** Look for messages that have expired */
    void updateExpired();

Q_SIGNALS:
    void unreadCountChanged(int count);

private:
    QList<MessageEntry> list;
    QList<MessageEntry::Status> shown; //!< the status that each row showed last
    std::function<qint64()> clock;
    int nUnread;

    void checkUnread();
};

/** Filter of the inbox. Hidden messages and spam are only shown when they are asked for. */
class MessageFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    enum Filter {
        Inbox,      //!< everything but hidden messages and spam
        Unread,
        Read,
        Expired,
        Orphaned,
        Hidden      //!< hidden messages and spam
    };

    explicit MessageFilterProxy(QObject* parent = nullptr);

    void setFilter(Filter filter);
    void setChannel(const QString& channel);
    void setText(const QString& text);
    bool isFiltered() const { return filter != Inbox || !channel.isEmpty() || !text.isEmpty(); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    Filter filter;
    QString channel;
    QString text;
};

#endif // RAVEN_QT_MESSAGETABLEMODEL_H
