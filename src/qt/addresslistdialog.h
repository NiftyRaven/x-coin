// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ADDRESSLISTDIALOG_H
#define RAVEN_QT_ADDRESSLISTDIALOG_H

#include "addresslistbackend.h"

#include <QAbstractTableModel>
#include <QDialog>
#include <QSortFilterProxyModel>

#include <functional>

class PlatformStyle;

QT_BEGIN_NAMESPACE
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QTableView;
QT_END_NAMESPACE

/** The addresses of the wallet as a table */
class WalletAddressModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    enum Column { Type, Address, Label, Transactions, Received, Balance, Assets, Path, COLUMNS };
    enum { EntryRole = Qt::UserRole, SortRole };

    explicit WalletAddressModel(QObject* parent = nullptr);

    void setEntries(const QList<WalletAddressEntry>& entries);
    const QList<WalletAddressEntry>& entries() const { return list; }
    void setCoinFormatter(const std::function<QString(qint64)>& formatter) { coinFormatter = formatter; }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    static QString assetsText(const QMap<QString, qint64>& assets);

private:
    QList<WalletAddressEntry> list;
    std::function<QString(qint64)> coinFormatter;
};

/** Filters of the address list: kind, state and text */
class WalletAddressFilter : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    enum Kind { AllKinds, Receiving, Change, WatchOnly };
    enum State { AllStates, Used, Unused, Funded };

    explicit WalletAddressFilter(QObject* parent = nullptr);
    void setKind(int kind);
    void setState(int state);
    void setText(const QString& text);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    int kind = AllKinds;
    int state = AllStates;
    QString text;
};

/**
 * Every address of the wallet, as in Electrum's Addresses tab: receiving and change, used and unused, what each holds in coins
 * and assets, and its label, which can be changed here.
 */
class AddressListDialog : public QDialog
{
    Q_OBJECT

public:
    AddressListDialog(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    /** The backend stays with the caller */
    void setBackend(AddressListBackend* backend);
    void setCoinFormatter(const std::function<QString(qint64)>& formatter);
    /** Hook for the receiving page: the user wants to receive on this address */
    QTableView* view() const { return table; }
    WalletAddressModel* model() const { return addressModel; }
    WalletAddressFilter* filter() const { return proxy; }
    /** Select a row by address; false if it isn't shown */
    bool selectAddress(const QString& address);
    QString selectedAddress() const;

public Q_SLOTS:
    void refresh();
    void copyAddress();
    void copyLabel();
    void editLabel();

Q_SIGNALS:
    /** A label was changed here */
    void labelChanged(const QString& address, const QString& label);

private Q_SLOTS:
    void filterChanged();
    void contextMenu(const QPoint& point);
    void selectionChanged();

private:
    AddressListBackend* backend = nullptr;
    WalletAddressModel* addressModel;
    WalletAddressFilter* proxy;
    QComboBox* kindBox;
    QComboBox* stateBox;
    QLineEdit* search;
    QTableView* table;
    QLabel* totals;
    QLabel* result;
    QMenu* menu;
    QPushButton* buttonCopy;
    QPushButton* buttonLabel;
};

#endif // RAVEN_QT_ADDRESSLISTDIALOG_H
