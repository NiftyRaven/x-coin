// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_ADDRESSLISTBACKEND_H
#define RAVEN_QT_ADDRESSLISTBACKEND_H

#include <QList>
#include <QMap>
#include <QString>

/** An address of this wallet, with what it holds and whether it was used. */
struct WalletAddressEntry
{
    QString address;
    QString label;
    bool fChange = false;       //!< made by the wallet for change; else a receiving address
    bool fWatchOnly = false;    //!< the wallet watches it but has no key
    int transactions = 0;       //!< transactions that paid to it
    qint64 received = 0;        //!< coins received in all
    qint64 balance = 0;         //!< coins it holds now, unconfirmed included
    QMap<QString, qint64> assets;   //!< assets it holds now
    QString path;               //!< derivation path of its key, if known

    bool isUsed() const { return transactions > 0; }
    bool hasBalance() const { return balance > 0 || !assets.isEmpty(); }
};

/** What the address list needs from the wallet. */
class AddressListBackend
{
public:
    virtual ~AddressListBackend() {}

    /** Every address of the wallet that is known: receiving, change that was used, watch-only */
    virtual QList<WalletAddressEntry> addresses() = 0;
    /** Give an address of this wallet a label (empty removes it) */
    virtual bool setLabel(const QString& address, const QString& label, QString& error) = 0;
};

#endif // RAVEN_QT_ADDRESSLISTBACKEND_H
