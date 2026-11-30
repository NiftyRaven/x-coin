// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_CHANNELTABLEMODEL_H
#define RAVEN_QT_CHANNELTABLEMODEL_H

#include <QAbstractTableModel>
#include <QMap>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QStringList>

/** A message channel, and what it is to this wallet. */
struct ChannelEntry
{
    QString name;
    bool fSubscribed = false;
    bool fOwned = false;    //!< the token is in the wallet: it can send
    int unread = 0;

    bool operator==(const ChannelEntry& other) const { return name == other.name && fSubscribed == other.fSubscribed && fOwned == other.fOwned && unread == other.unread; }
};

/** The channels that are subscribed to, owned, or known from the assets of the wallet or a search. */
class ChannelTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum ColumnIndex {
        Name,
        Kind,
        Subscribed,
        Owned,
        Unread,
        Notify,
        ColumnCount
    };

    enum RoleIndex {
        SortRole = Qt::UserRole,
        NameRole,
        SubscribedRole,
        OwnedRole
    };

    /** The channels whose messages are announced */
    enum NotifyMode {
        NotifyAll,
        NotifyChosen,
        NotifyNone
    };

    explicit ChannelTableModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    void setChannels(const QStringList& subscribed, const QStringList& owned, const QStringList& available);
    void setUnread(const QMap<QString, int>& unread);
    /** The channels that the user chose for notifications */
    void setNotify(const QSet<QString>& channels);
    const QSet<QString>& notify() const { return setNotified; }
    void setNotifyMode(NotifyMode mode);
    bool notifies(const QString& name) const;

    const ChannelEntry& channel(int row) const { return list.at(row); }
    int rowOf(const QString& name) const;

    /** NAME~TAG, not the owner token NAME! */
    static bool isMessageChannel(const QString& name) { return name.contains('~'); }

Q_SIGNALS:
    void notifyChanged();

private:
    QList<ChannelEntry> list; //!< sorted by name
    QMap<QString, int> mapUnread;
    QSet<QString> setNotified;
    NotifyMode notifyMode;

    void setList(const QList<ChannelEntry>& entries);
};

class ChannelFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    enum Filter {
        All,
        Subscribed,
        Owned,
        Available   //!< neither subscribed nor owned
    };

    explicit ChannelFilterProxy(QObject* parent = nullptr);

    void setFilter(Filter filter);
    void setText(const QString& text);
    bool isFiltered() const { return filter != All || !text.isEmpty(); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    Filter filter;
    QString text;
};

#endif // RAVEN_QT_CHANNELTABLEMODEL_H
