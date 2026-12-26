// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ASSETLISTMODEL_H
#define RAVEN_QT_ASSETLISTMODEL_H

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QStringList>
#include <QVariant>
#include <QVector>

/** What a list of the asset area shows, as text. */
struct AssetListRow
{
    QString id;               //!< the same while the row is about the same thing
    QStringList texts;        //!< one per column
    QVector<QVariant> keys;   //!< what to sort by; the text if it is shorter or invalid
    QString toolTip;
};

/** Model of the lists of the asset area. The page turns what it has into rows. */
class AssetListModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum {
        IdRole = Qt::UserRole,
        SortRole
    };

    /** The columns in numbers are aligned to the right and shown in a fixed pitch font */
    AssetListModel(const QStringList& headers, const QList<int>& numbers, QObject* parent);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    /** The selection stays if the rows are about the same things as before */
    void setRows(const QList<AssetListRow>& rows);
    const AssetListRow& row(int n) const { return rows[n]; }
    /** -1 if there is none */
    int rowOf(const QString& id) const;

private:
    const QStringList headers;
    const QList<int> numbers;
    QList<AssetListRow> rows;
};

/** Sorts by the keys and filters by a text in any column. */
class AssetListProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit AssetListProxy(QObject* parent);

    void setText(const QString& text);
    bool isFiltered() const { return !text.isEmpty(); }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

private:
    QString text;
};

#endif // RAVEN_QT_ASSETLISTMODEL_H
