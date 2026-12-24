// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "coremessagingbackend.h"

#include "clientmodel.h"
#include "guiutil.h"
#include "optionsmodel.h"
#include "ravenunits.h"
#include "walletmodel.h"

#include "assets/assets.h"
#include "assets/messages.h"
#include "policy/policy.h"
#include "sync.h"
#include "ui_interface.h"
#include "validation.h"
#include "wallet/coincontrol.h"
#include "wallet/wallet.h"

#include <QDateTime>
#include <QTimer>

static const int REPORT_DELAY = 250;       // milliseconds
static const size_t MAX_SEARCH_RESULTS = 500;

namespace {

MessageEntry::Status StatusFromCore(MessageStatus status)
{
    switch (status) {
    case MessageStatus::READ: return MessageEntry::Read;
    case MessageStatus::UNREAD: return MessageEntry::Unread;
    case MessageStatus::EXPIRED: return MessageEntry::Expired;
    case MessageStatus::SPAM: return MessageEntry::Spam;
    case MessageStatus::HIDDEN: return MessageEntry::Hidden;
    case MessageStatus::ORPHAN: return MessageEntry::Orphaned;
    default: return MessageEntry::Error;
    }
}

bool StatusToCore(MessageEntry::Status status, MessageStatus& ret)
{
    switch (status) {
    case MessageEntry::Read: ret = MessageStatus::READ; return true;
    case MessageEntry::Unread: ret = MessageStatus::UNREAD; return true;
    case MessageEntry::Spam: ret = MessageStatus::SPAM; return true;
    case MessageEntry::Hidden: ret = MessageStatus::HIDDEN; return true;
    default: return false;
    }
}

MessageEntry EntryFromCore(const CMessage& message)
{
    MessageEntry entry;
    entry.txid = QString::fromStdString(message.out.hash.GetHex());
    entry.n = message.out.n;
    entry.channel = QString::fromStdString(message.strName);
    entry.hash = QString::fromStdString(EncodeAssetData(message.ipfsHash));
    entry.time = message.time;
    entry.expires = message.nExpiredTime;
    entry.height = message.nBlockHeight;
    entry.status = StatusFromCore(message.status);
    return entry;
}

class CorePendingMessage : public PendingMessage
{
public:
    explicit CorePendingMessage(CWallet* pwallet) : reservekey(pwallet) {}

    CWalletTx transaction;
    CReserveKey reservekey;
};

} // namespace

CoreMessagingBackend::CoreMessagingBackend(QObject* parent) :
    MessagingBackend(parent),
    clientModel(nullptr),
    walletModel(nullptr),
    fMessagesChanged(false),
    fChannelsChanged(false),
    fRetryWallet(false),
    cachedStatus(AssetFeatureStatus::Unavailable, tr("Loading...")),
    fWorking(false),
    fCancel(false)
{
    reportTimer = new QTimer(this);
    reportTimer->setSingleShot(true);
    connect(reportTimer, SIGNAL(timeout()), this, SLOT(reportChanges()));

    // These come from other threads, with locks held: only queue them
    messageConnection = uiInterface.NotifyMessageChanged.connect([this](const COutPoint& out, ChangeType status) {
        const QString id = QString::fromStdString(out.hash.GetHex()) + ":" + QString::number(out.n);
        QMetaObject::invokeMethod(this, "coreMessageChanged", Qt::QueuedConnection, Q_ARG(QString, id), Q_ARG(bool, status == CT_NEW));
    });
    channelConnection = uiInterface.NotifyMessageChannelChanged.connect([this](const std::string&, bool) {
        QMetaObject::invokeMethod(this, "coreChannelChanged", Qt::QueuedConnection);
    });
}

CoreMessagingBackend::~CoreMessagingBackend()
{
    messageConnection.disconnect();
    channelConnection.disconnect();
    fCancel = true;
    if (workThread.joinable())
        workThread.join();
}

void CoreMessagingBackend::setClientModel(ClientModel* _clientModel)
{
    if (clientModel)
        disconnect(clientModel, 0, this, 0);
    clientModel = _clientModel;
    if (clientModel)
        connect(clientModel, SIGNAL(numBlocksChanged(int,QDateTime,double,bool)), this, SLOT(chainChanged()));
    chainChanged();
}

void CoreMessagingBackend::setWalletModel(WalletModel* _walletModel)
{
    if (walletModel)
        disconnect(walletModel, 0, this, 0);
    walletModel = _walletModel;
    cachedOwned.clear();
    cachedWallet.clear();
    if (walletModel) {
        connect(walletModel, SIGNAL(balanceChanged(CAmount,CAmount,CAmount,CAmount,CAmount,CAmount)), this, SLOT(walletChanged()));
        connect(walletModel, SIGNAL(encryptionStatusChanged(int)), this, SIGNAL(statusChanged()));
    }
    walletChanged();
}

AssetFeatureStatus CoreMessagingBackend::status() const
{
    if (!fMessaging)
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::Disabled, tr("Messaging is switched off. Remove the option disablemessaging and restart to use it."));

    if (!pmessagedb || !pmessagechanneldb || !pMessagesCache || !pMessageSubscribedChannelsCache)
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::Unavailable, tr("The message database is not available. A restart might help."));

    // Don't stop the GUI while a block is being connected
    TRY_LOCK(cs_main, lockMain);
    if (!lockMain)
        return cachedStatus;

    if (!AreMessagesDeployed()) {
        if (IsInitialBlockDownload())
            return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::NotActive, tr("The blocks that activate messaging have not been downloaded yet. Messaging can be used when the synchronization has passed them."));
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::NotActive, tr("Messaging is not active on this chain yet."));
    }

    if (IsInitialBlockDownload())
        return cachedStatus = AssetFeatureStatus(AssetFeatureStatus::Syncing, tr("The node is still synchronizing. Messages and channels may be missing until it has finished."));

    return cachedStatus = AssetFeatureStatus();
}

bool CoreMessagingBackend::isSyncing() const
{
    return cachedStatus.state == AssetFeatureStatus::Syncing || cachedStatus.state == AssetFeatureStatus::NotActive;
}

QList<MessageEntry> CoreMessagingBackend::messages() const
{
    QList<MessageEntry> list;
    for (const CMessage& message : GetStoredMessages())
        list.append(EntryFromCore(message));
    return list;
}

bool CoreMessagingBackend::setMessageStatus(const MessageEntry& message, MessageEntry::Status status)
{
    MessageStatus coreStatus;
    return StatusToCore(status, coreStatus) && SetMessageStatus(COutPoint(uint256S(message.txid.toStdString()), message.n), coreStatus);
}

QStringList CoreMessagingBackend::subscribedChannels() const
{
    QStringList list;
    for (const std::string& name : GetSubscribedChannels())
        list.append(QString::fromStdString(name));
    return list;
}

void CoreMessagingBackend::readWallet() const
{
    if (!walletModel || !walletModel->getWallet())
        return;

    CWallet* wallet = walletModel->getWallet();
    TRY_LOCK(cs_main, lockMain);
    if (!lockMain) {
        fRetryWallet = true;
        return;
    }
    TRY_LOCK(wallet->cs_wallet, lockWallet);
    if (!lockWallet) {
        fRetryWallet = true;
        return;
    }

    std::map<std::string, std::vector<COutput> > mapAssetCoins;
    wallet->AvailableAssets(mapAssetCoins);

    cachedOwned.clear();
    QSet<QString> setWallet;
    for (const auto& item : mapAssetCoins) {
        AssetType type;
        std::string name = item.first;
        if (item.second.empty() || !IsAssetNameValid(name, type))
            continue;
        if (type == AssetType::OWNER || type == AssetType::MSGCHANNEL)
            cachedOwned.append(QString::fromStdString(name));
        else if (type == AssetType::UNIQUE)
            name = GetParentName(name);

        std::string channel;
        std::string strError;
        if (GetChannelName(name, channel, strError))
            setWallet.insert(QString::fromStdString(channel));
    }
    cachedWallet = setWallet.values();
    cachedWallet.sort();
}

QStringList CoreMessagingBackend::ownedChannels() const
{
    readWallet();
    return cachedOwned;
}

QStringList CoreMessagingBackend::walletChannels() const
{
    return cachedWallet;
}

bool CoreMessagingBackend::subscribe(const QString& name, QString& channel, QString& error)
{
    std::string strChannel;
    std::string strError;
    if (!GetChannelName(name.toStdString(), strChannel, strError)) {
        error = tr("\"%1\" is not the name of a channel. Channels are called NAME! (also NAME/SUB!) or NAME~TAG, where NAME is an identity root.").arg(name);
        return false;
    }
    channel = QString::fromStdString(strChannel);
    LOCK(cs_messaging);
    AddChannel(strChannel);
    return true;
}

bool CoreMessagingBackend::unsubscribe(const QString& channel, QString& error)
{
    Q_UNUSED(error);
    LOCK(cs_messaging);
    RemoveChannel(channel.toStdString());
    return true;
}

bool CoreMessagingBackend::startWork(std::function<void()> work)
{
    if (fWorking)
        return false;
    if (workThread.joinable())
        workThread.join();
    fWorking = true;
    fCancel = false;
    workThread = std::thread([work]() {
        RenameThread("raven-msgwork");
        work();
    });
    return true;
}

bool CoreMessagingBackend::startSearch(const QString& prefix)
{
    const std::string strPrefix = prefix.trimmed().toStdString();
    return startWork([this, strPrefix]() {
        std::vector<std::string> vChannels;
        std::string strError;
        QStringList list;
        if (FindChannels(strPrefix, MAX_SEARCH_RESULTS, vChannels, strError)) {
            for (const std::string& name : vChannels)
                list.append(QString::fromStdString(name));
        }
        QMetaObject::invokeMethod(this, "workDone", Qt::QueuedConnection, Q_ARG(bool, true), Q_ARG(QStringList, list), Q_ARG(int, list.size()), Q_ARG(QString, QString::fromStdString(strError)));
    });
}

bool CoreMessagingBackend::reportScan(int nHeight, int nTipHeight, int& nLast)
{
    const int nPercent = nTipHeight > 0 ? std::min(100, (int)(100LL * nHeight / nTipHeight)) : 100;
    if (nPercent != nLast) {
        nLast = nPercent;
        QMetaObject::invokeMethod(this, "workProgress", Qt::QueuedConnection, Q_ARG(int, nPercent));
    }
    return !fCancel;
}

bool CoreMessagingBackend::startChannelScan()
{
    if (!walletModel || !walletModel->getWallet())
        return false;

    CWallet* wallet = walletModel->getWallet();
    return startWork([this, wallet]() {
        const std::set<std::string> setBefore = GetSubscribedChannels();
        std::string strError;
        int nLast = -1;
        ScanForMessageChannels(wallet, strError, [this, &nLast](int nHeight, int nTipHeight) { return reportScan(nHeight, nTipHeight, nLast); });
        int nFound = 0;
        for (const std::string& name : GetSubscribedChannels())
            nFound += !setBefore.count(name);
        QMetaObject::invokeMethod(this, "workDone", Qt::QueuedConnection, Q_ARG(bool, false), Q_ARG(QStringList, QStringList()), Q_ARG(int, nFound), Q_ARG(QString, QString::fromStdString(strError)));
    });
}

bool CoreMessagingBackend::startMessageScan(const QStringList& channels, int startHeight)
{
    std::set<std::string> setChannels;
    for (const QString& name : channels)
        setChannels.insert(name.toStdString());

    return startWork([this, setChannels, startHeight]() {
        std::string strError;
        int nFound = 0;
        int nLast = -1;
        ScanForMessages(setChannels, startHeight, nFound, strError, [this, &nLast](int nHeight, int nTipHeight) { return reportScan(nHeight, nTipHeight, nLast); });
        QMetaObject::invokeMethod(this, "workDone", Qt::QueuedConnection, Q_ARG(bool, false), Q_ARG(QStringList, QStringList()), Q_ARG(int, nFound), Q_ARG(QString, QString::fromStdString(strError)));
    });
}

void CoreMessagingBackend::cancelWork()
{
    fCancel = true;
}

void CoreMessagingBackend::workDone(bool fSearch, const QStringList& channels, int found, const QString& error)
{
    fWorking = false;
    if (fSearch)
        Q_EMIT searchFinished(channels, error);
    else
        Q_EMIT scanFinished(found, error);
}

bool CoreMessagingBackend::checkHash(const QString& hash) const
{
    std::string strError;
    return CheckMessageHash(hash.toStdString(), strError);
}

bool CoreMessagingBackend::isWalletLocked() const
{
    return walletModel && walletModel->getEncryptionStatus() == WalletModel::Locked;
}

std::shared_ptr<void> CoreMessagingBackend::unlockWallet()
{
    if (!walletModel)
        return nullptr;

    std::shared_ptr<WalletModel::UnlockContext> context = std::make_shared<WalletModel::UnlockContext>(walletModel->requestUnlock());
    if (!context->isValid())
        return nullptr;
    return context;
}

std::unique_ptr<PendingMessage> CoreMessagingBackend::prepareMessage(const QString& channel, const QString& hash, qint64 expires, QString& error)
{
    if (!walletModel || !walletModel->getWallet())
        return nullptr;

    std::unique_ptr<CorePendingMessage> message(new CorePendingMessage(walletModel->getWallet()));
    message->channel = channel;
    message->hash = hash;
    message->expires = expires;

    std::pair<int, std::string> coreError;
    CAmount nFee = 0;
    CCoinControl coinControl;
    if (!CreateMessageTransaction(walletModel->getWallet(), coinControl, channel.toStdString(), hash.toStdString(), expires, coreError, message->transaction, message->reservekey, nFee)) {
        error = QString::fromStdString(coreError.second);
        return nullptr;
    }

    message->fee = nFee;
    message->size = GetVirtualTransactionSize(*message->transaction.tx);
    return std::unique_ptr<PendingMessage>(message.release());
}

bool CoreMessagingBackend::sendMessage(PendingMessage& message, QString& txid, QString& error)
{
    CorePendingMessage* pending = dynamic_cast<CorePendingMessage*>(&message);
    if (!pending || !walletModel || !walletModel->getWallet())
        return false;

    std::pair<int, std::string> coreError;
    std::string strTxid;
    {
        LOCK2(cs_main, walletModel->getWallet()->cs_wallet);
        if (!SendAssetTransaction(walletModel->getWallet(), pending->transaction, pending->reservekey, coreError, strTxid)) {
            error = QString::fromStdString(coreError.second);
            return false;
        }
    }
    txid = QString::fromStdString(strTxid);
    return true;
}

QString CoreMessagingBackend::formatAmount(qint64 amount) const
{
    const int nUnit = walletModel && walletModel->getOptionsModel() ? walletModel->getOptionsModel()->getDisplayUnit() : (int)RavenUnits::RVN;
    return RavenUnits::formatWithUnit(nUnit, amount);
}

QString CoreMessagingBackend::gatewayUrl() const
{
    return walletModel && walletModel->getOptionsModel() ? walletModel->getOptionsModel()->getIpfsUrl() : QString();
}

void CoreMessagingBackend::startReport()
{
    if (!reportTimer->isActive())
        reportTimer->start(REPORT_DELAY);
}

void CoreMessagingBackend::coreMessageChanged(const QString& id, bool fNew)
{
    fMessagesChanged = true;
    // While syncing, a message is old when it arrives. Work in this process finds old ones too.
    if (fNew && cachedStatus.state == AssetFeatureStatus::Ready && !fWorking)
        setArrived.insert(id);
    startReport();
}

void CoreMessagingBackend::coreChannelChanged()
{
    fChannelsChanged = true;
    startReport();
}

void CoreMessagingBackend::walletChanged()
{
    fChannelsChanged = true;
    startReport();
}

void CoreMessagingBackend::chainChanged()
{
    const AssetFeatureStatus before = cachedStatus;
    if (status() != before)
        Q_EMIT statusChanged();
    if (fRetryWallet)
        walletChanged();
    if (cachedStatus.state == AssetFeatureStatus::Unavailable && fMessaging)
        startReport(); // the node was busy, or is still loading
}

void CoreMessagingBackend::reportChanges()
{
    if (cachedStatus.state == AssetFeatureStatus::Unavailable)
        chainChanged();

    if (fChannelsChanged) {
        fChannelsChanged = false;
        fRetryWallet = false;
        Q_EMIT channelsChanged();
        if (fRetryWallet)
            walletChanged(); // the wallet was busy
    }

    if (fMessagesChanged) {
        fMessagesChanged = false;
        Q_EMIT messagesChanged();

        QList<MessageEntry> arrived;
        if (!setArrived.isEmpty()) {
            for (const MessageEntry& message : messages()) {
                if (setArrived.contains(message.id()) && message.status == MessageEntry::Unread)
                    arrived.append(message);
            }
            setArrived.clear();
        }
        if (!arrived.isEmpty())
            Q_EMIT messagesArrived(arrived);
    }
}
