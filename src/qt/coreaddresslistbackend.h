// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_COREADDRESSLISTBACKEND_H
#define RAVEN_QT_COREADDRESSLISTBACKEND_H

#include "addresslistbackend.h"

class AddressListDialog;
class CWallet;
class PlatformStyle;
class WalletModel;

QT_BEGIN_NAMESPACE
class QWidget;
QT_END_NAMESPACE

/** The addresses of one wallet, read from its transactions and its address book. */
class CoreAddressListBackend : public AddressListBackend
{
public:
    explicit CoreAddressListBackend(CWallet* wallet);

    QList<WalletAddressEntry> addresses() override;
    bool setLabel(const QString& address, const QString& label, QString& error) override;

private:
    CWallet* wallet;
};

/** Open the address list of a wallet; it deletes itself when it is closed and follows the wallet */
AddressListDialog* OpenAddressListDialog(const PlatformStyle* platformStyle, WalletModel* walletModel, QWidget* parent);

#endif // RAVEN_QT_COREADDRESSLISTBACKEND_H
