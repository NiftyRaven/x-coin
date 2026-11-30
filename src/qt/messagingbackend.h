// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_MESSAGINGBACKEND_H
#define RAVEN_QT_MESSAGINGBACKEND_H

#include "assetpage.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

/** A stored message, without types of the core. */
struct MessageEntry
{
    enum Status {
        Read,
        Unread,
        Expired,
        Spam,
        Hidden,
        Orphaned,
        Error
    };

    QString txid;
    quint32 n = 0;
    QString channel;
    QString hash;       //!< IPFS hash or txid
    qint64 time = 0;    //!< time of the block
    qint64 expires = 0; //!< 0 if it doesn't expire
    int height = 0;
    Status status = Unread;

    QString id() const { return txid + ":" + QString::number(n); }
    bool isExpired(qint64 now) const { return expires != 0 && expires <= now; }
    /** A message that has expired says so, unless there is more to say */
    Status statusAt(qint64 now) const { return isExpired(now) && (status == Read || status == Unread) ? Expired : status; }
    /** An IPFS hash can be opened with a gateway, a txid can't */
    static bool isIpfsHash(const QString& hash) { return hash.size() == 46 && hash.startsWith("Qm"); }
};

/** A message that was prepared for sending, with its fee. */
class PendingMessage
{
public:
    virtual ~PendingMessage() {}

    QString channel;
    QString hash;
    qint64 expires = 0;
    qint64 fee = 0;
    unsigned int size = 0; //!< virtual size in bytes
};

/**
 * What the messaging page needs from the core and the wallet. The page and its models only know this interface, so they
 * can be tested without a node, and are the same on every chain.
 */
class MessagingBackend : public QObject
{
    Q_OBJECT

public:
    explicit MessagingBackend(QObject* parent = nullptr) : QObject(parent) {}

    /** Whether messaging can be used */
    virtual AssetFeatureStatus status() const = 0;
    virtual bool isSyncing() const = 0;

    virtual QList<MessageEntry> messages() const = 0;
    /** Set Read, Unread, Spam or Hidden. Fails for a message that was orphaned meanwhile. */
    virtual bool setMessageStatus(const MessageEntry& message, MessageEntry::Status status) = 0;

    virtual QStringList subscribedChannels() const = 0;
    /** The channels whose token is in the wallet: it can send on them */
    virtual QStringList ownedChannels() const = 0;
    /** The channels of the assets in the wallet */
    virtual QStringList walletChannels() const = 0;

    /** The name of the channel is completed ("NAME" to "NAME!") */
    virtual bool subscribe(const QString& name, QString& channel, QString& error) = 0;
    virtual bool unsubscribe(const QString& channel, QString& error) = 0;

    /** Work in the background, one at a time. Returns false if there is work already. */
    virtual bool startSearch(const QString& prefix) = 0;                                 //!< channels on the chain
    virtual bool startChannelScan() = 0;                                                 //!< blocks, for channels of the wallet
    virtual bool startMessageScan(const QStringList& channels, int startHeight) = 0;     //!< blocks, for old messages
    virtual void cancelWork() = 0;
    virtual bool isWorking() const = 0;

    virtual bool checkHash(const QString& hash) const = 0;
    virtual bool isWalletLocked() const = 0;
    /** Ask for the passphrase if it is needed. The wallet stays unlocked as long as the result lives; null if it was cancelled. */
    virtual std::shared_ptr<void> unlockWallet() = 0;
    virtual std::unique_ptr<PendingMessage> prepareMessage(const QString& channel, const QString& hash, qint64 expires, QString& error) = 0;
    virtual bool sendMessage(PendingMessage& message, QString& txid, QString& error) = 0;

    virtual QString formatAmount(qint64 amount) const = 0;
    /** Address of the IPFS viewer of the user, with %s for the hash */
    virtual QString gatewayUrl() const = 0;

Q_SIGNALS:
    void statusChanged();
    void messagesChanged();
    void channelsChanged();
    /** New messages of subscribed channels, not while the node is syncing */
    void messagesArrived(const QList<MessageEntry>& messages);
    void workProgress(int percent);
    /** error is empty on success. channels: result of a search; found: messages or channels that are new */
    void searchFinished(const QStringList& channels, const QString& error);
    void scanFinished(int found, const QString& error);
};

#endif // RAVEN_QT_MESSAGINGBACKEND_H
