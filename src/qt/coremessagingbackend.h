// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_COREMESSAGINGBACKEND_H
#define RAVEN_QT_COREMESSAGINGBACKEND_H

#include "messagingbackend.h"

#include <QSet>

#include <atomic>
#include <thread>

#include <boost/signals2/connection.hpp>

class ClientModel;
class WalletModel;

QT_BEGIN_NAMESPACE
class QDateTime;
class QTimer;
QT_END_NAMESPACE

/** The messaging backend of the node and the wallet that run in this process. */
class CoreMessagingBackend : public MessagingBackend
{
    Q_OBJECT

public:
    explicit CoreMessagingBackend(QObject* parent = nullptr);
    ~CoreMessagingBackend();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

    AssetFeatureStatus status() const override;
    bool isSyncing() const override;
    QList<MessageEntry> messages() const override;
    bool setMessageStatus(const MessageEntry& message, MessageEntry::Status status) override;
    QStringList subscribedChannels() const override;
    QStringList ownedChannels() const override;
    QStringList walletChannels() const override;
    bool subscribe(const QString& name, QString& channel, QString& error) override;
    bool unsubscribe(const QString& channel, QString& error) override;
    bool startSearch(const QString& prefix) override;
    bool startChannelScan() override;
    bool startMessageScan(const QStringList& channels, int startHeight) override;
    void cancelWork() override;
    bool isWorking() const override { return fWorking; }
    bool checkHash(const QString& hash) const override;
    bool isWalletLocked() const override;
    std::shared_ptr<void> unlockWallet() override;
    std::unique_ptr<PendingMessage> prepareMessage(const QString& channel, const QString& hash, qint64 expires, QString& error) override;
    bool sendMessage(PendingMessage& message, QString& txid, QString& error) override;
    QString formatAmount(qint64 amount) const override;
    QString gatewayUrl() const override;

private Q_SLOTS:
    void coreMessageChanged(const QString& id, bool fNew);
    void coreChannelChanged();
    void walletChanged();
    void chainChanged();
    void reportChanges();
    void workDone(bool fSearch, const QStringList& channels, int found, const QString& error);

private:
    ClientModel* clientModel;
    WalletModel* walletModel;

    // Changes are collected, so that a block or a sync doesn't reload the lists again and again
    QTimer* reportTimer;
    bool fMessagesChanged;
    bool fChannelsChanged;
    QSet<QString> setArrived;
    mutable bool fRetryWallet;

    mutable AssetFeatureStatus cachedStatus;
    mutable QStringList cachedOwned;
    mutable QStringList cachedWallet;

    std::thread workThread;
    bool fWorking;
    std::atomic<bool> fCancel;

    boost::signals2::scoped_connection messageConnection;
    boost::signals2::scoped_connection channelConnection;

    void startReport();
    void readWallet() const;
    bool startWork(std::function<void()> work);
    /** Progress of a scan, called on the thread of the work */
    bool reportScan(int nHeight, int nTipHeight, int& nLast);
};

#endif // RAVEN_QT_COREMESSAGINGBACKEND_H
