// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_WATCHONLYDIALOG_H
#define RAVEN_QT_WATCHONLYDIALOG_H

#include "addresslistbackend.h"
#include "corepsbtbackend.h"

#include <QDialog>

#include <functional>

class AssetWorker;
class PlatformStyle;
class WalletAddressFilter;
class WalletAddressModel;

QT_BEGIN_NAMESPACE
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
QT_END_NAMESPACE

/** What the watch-only dialog needs: importing and removing; the list comes from the address list. */
class WatchOnlyBackend : public AddressListBackend
{
public:
    /** An address, a public key (hex) or a script (hex). Rescanning can take long: called from a worker. */
    virtual bool importWatch(const QString& what, const QString& label, bool fRescan, QString& error) = 0;
    virtual bool removeWatch(const QString& address, QString& error) = 0;
    virtual bool isAddress(const QString& text) const = 0;
    /** Whether the node can stop watching an address (removewatchonly); the Remove button is hidden when it can't */
    virtual bool canRemove() const { return true; }
};

/** importaddress, importpubkey and removewatchonly through the RPC interface; the addresses from the wallet */
class CoreWatchOnlyBackend : public WatchOnlyBackend
{
public:
    CoreWatchOnlyBackend(AddressListBackend* addresses, const CoreCaller& caller);
    QList<WalletAddressEntry> addresses() override;
    bool setLabel(const QString& address, const QString& label, QString& error) override;
    bool importWatch(const QString& what, const QString& label, bool fRescan, QString& error) override;
    bool removeWatch(const QString& address, QString& error) override;
    bool isAddress(const QString& text) const override;
    /** X Coin: only when the node has removewatchonly (it doesn't yet) */
    bool canRemove() const override;

    /** The RPC and its arguments for what was typed */
    static UniValue importCall(const QString& what, const QString& label, bool fRescan, bool fAddress, std::string& method);

private:
    AddressListBackend* list;
    CoreCaller call;
};

/**
 * Addresses this wallet watches without having their keys: import one (address, public key or script), see what each holds in
 * coins and assets, remove one. Electrum's watch-only wallets, for single addresses (an xpub needs descriptor wallets in the core).
 */
class WatchOnlyDialog : public QDialog
{
    Q_OBJECT

public:
    WatchOnlyDialog(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    /** The backend stays with the caller */
    void setBackend(WatchOnlyBackend* backend);
    void setCoinFormatter(const std::function<QString(qint64)>& formatter);
    bool isWorking() const;
    QTableView* view() const { return table; }

public Q_SLOTS:
    void refresh();
    void importClicked();
    void removeClicked();

private Q_SLOTS:
    void inputChanged();

private:
    QString selectedAddress() const;

    WatchOnlyBackend* backend = nullptr;
    AssetWorker* worker;
    std::function<QString(qint64)> coinFormatter;
    WalletAddressModel* model;
    WalletAddressFilter* proxy;
    QLineEdit* input;
    QLineEdit* label;
    QCheckBox* rescan;
    QPushButton* buttonImport;
    QPushButton* buttonRemove;
    QTableView* table;
    QLabel* totals;
    QLabel* result;
};

#endif // RAVEN_QT_WATCHONLYDIALOG_H
