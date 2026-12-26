// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "coreaddresslistbackend.h"

#include "addresslistdialog.h"
#include "corecall.h"
#include "walletmodel.h"

#include "assets/assets.h"
#include "base58.h"
#include "validation.h"
#include "wallet/wallet.h"

#include <map>
#include <set>

CoreAddressListBackend::CoreAddressListBackend(CWallet* _wallet) : wallet(_wallet)
{
}

QList<WalletAddressEntry> CoreAddressListBackend::addresses()
{
    QList<WalletAddressEntry> result;
    if (!wallet)
        return result;

    std::map<std::string, WalletAddressEntry> entries;
    std::map<std::string, std::set<uint256> > txs;
    auto entry = [&](const CTxDestination& dest) -> WalletAddressEntry& {
        const std::string address = EncodeDestination(dest);
        WalletAddressEntry& e = entries[address];
        if (e.address.isEmpty()) {
            e.address = QString::fromStdString(address);
            auto book = wallet->mapAddressBook.find(dest);
            if (book != wallet->mapAddressBook.end()) {
                e.label = QString::fromStdString(book->second.name);
                e.fChange = book->second.purpose == "change";
            }
            auto meta = wallet->mapKeyMetadata.find(dest);
            if (meta != wallet->mapKeyMetadata.end())
                e.path = QString::fromStdString(meta->second.hdKeypath);
            const isminetype mine = ::IsMine(*wallet, dest);
            e.fWatchOnly = (mine & ISMINE_WATCH_ONLY) && !(mine & ISMINE_SPENDABLE);   // solvable (key known) or not
        }
        return e;
    };

    LOCK2(cs_main, wallet->cs_wallet);
    for (const auto& item : wallet->mapAddressBook) {
        if (::IsMine(*wallet, item.first) == ISMINE_NO || !IsValidDestination(item.first))
            continue;
        entry(item.first);
    }
    for (const auto& item : wallet->mapWallet) {
        const CWalletTx& wtx = item.second;
        const int depth = wtx.GetDepthInMainChain();
        if (depth < 0)
            continue;   // conflicted
        for (unsigned int i = 0; i < wtx.tx->vout.size(); i++) {
            const CTxOut& txout = wtx.tx->vout[i];
            if (wallet->IsMine(txout) == ISMINE_NO)
                continue;
            CTxDestination dest;
            if (!ExtractDestination(txout.scriptPubKey, dest))
                continue;
            WalletAddressEntry& e = entry(dest);
            if (!wallet->mapAddressBook.count(dest) && wallet->IsChange(txout))
                e.fChange = true;
            txs[e.address.toStdString()].insert(wtx.GetHash());
            std::string name;
            CAmount amount = 0;
            const bool fAsset = GetAssetInfoFromScript(txout.scriptPubKey, name, amount);
            if (!fAsset)
                e.received += txout.nValue;
            if (wallet->IsSpent(wtx.GetHash(), i) || (wtx.IsCoinBase() && wtx.GetBlocksToMaturity() > 0) || (depth == 0 && !wtx.InMempool()))
                continue;
            if (fAsset)
                e.assets[QString::fromStdString(name)] += amount;
            else
                e.balance += txout.nValue;
        }
    }
    for (auto& item : entries) {
        item.second.transactions = txs[item.first].size();
        result << item.second;
    }
    return result;
}

bool CoreAddressListBackend::setLabel(const QString& address, const QString& label, QString& error)
{
    if (!wallet)
        return false;
    const CTxDestination dest = DecodeDestination(address.toStdString());
    if (!IsValidDestination(dest)) {
        error = QObject::tr("Not a valid address");
        return false;
    }
    LOCK(wallet->cs_wallet);
    if (::IsMine(*wallet, dest) == ISMINE_NO) {
        error = QObject::tr("The address is not in this wallet");
        return false;
    }
    auto book = wallet->mapAddressBook.find(dest);
    // A change address keeps its own purpose, so that it isn't offered for receiving
    const std::string purpose = book != wallet->mapAddressBook.end() ? book->second.purpose : std::string("change");
    if (!wallet->SetAddressBook(dest, label.toStdString(), purpose)) {
        error = QObject::tr("The label can't be saved");
        return false;
    }
    return true;
}

AddressListDialog* OpenAddressListDialog(const PlatformStyle* platformStyle, WalletModel* walletModel, QWidget* parent)
{
    AddressListDialog* dialog = new AddressListDialog(platformStyle, parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    CoreAddressListBackend* backend = new CoreAddressListBackend(walletModel ? walletModel->getWallet() : nullptr);
    QObject::connect(dialog, &QObject::destroyed, [backend]() { delete backend; });
    dialog->setCoinFormatter([walletModel](qint64 amount) { return FormatCoins(walletModel, amount); });
    dialog->setBackend(backend);
    if (walletModel)
        QObject::connect(walletModel, SIGNAL(balanceChanged(CAmount, CAmount, CAmount, CAmount, CAmount, CAmount)), dialog, SLOT(refresh()));
    dialog->show();
    return dialog;
}
