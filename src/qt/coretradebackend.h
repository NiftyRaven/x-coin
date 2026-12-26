// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_CORETRADEBACKEND_H
#define RAVEN_QT_CORETRADEBACKEND_H

#include "tradebackend.h"

class AssetWorker;
class ClientModel;
class CWallet;
class WalletModel;
class UniValue;

QT_BEGIN_NAMESPACE
class QTimer;
QT_END_NAMESPACE

/** Offers and HTLCs of this node and one wallet, through the RPC functions (createoffer, takeoffer, ... createhtlc). */
class CoreTradeBackend : public TradeBackend
{
    Q_OBJECT

public:
    explicit CoreTradeBackend(QObject* parent = nullptr);
    ~CoreTradeBackend();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

    AssetFeatureStatus status() const override;
    int height() const override { return nCachedHeight; }
    bool assetsOnScriptHash() const override { return fCachedP2SH; }
    QList<OfferView> myOffers() const override { return cachedOffers; }
    QList<HTLCView> myHTLCs() const override { return cachedHTLCs; }
    QList<TradeAmount> myAssets() const override { return cachedAssets; }
    bool startDecode(const QString& text) override;
    bool startCreate(const OfferRequest& request, bool fDryRun) override;
    bool startTake(const QString& text, const QString& address, bool fAllowOwnerToken, bool fDryRun) override;
    bool startCancel(const QString& what, bool fDryRun) override;
    bool startCreateHTLC(const HTLCRequest& request, bool fDryRun) override;
    bool startDecodeHTLC(const QString& text) override;
    bool startSpendHTLC(const QString& script, const QString& secret, const QString& fundTxid, bool fRefund, bool fDryRun) override;
    bool isWorking() const override;
    QStringList tokenWarnings(const QString& token) const override;
    QString newPubkey() override;
    bool isWalletLocked() const override;
    std::shared_ptr<void> unlockWallet() override;
    QString formatCoins(qint64 amount) const override;
    QString coinName() const override;

    /** Readers of the RPC results, shared with the tests */
    static TradeAmount amountFromJson(const UniValue& value);
    static OfferView offerFromJson(const UniValue& value);
    static HTLCView htlcFromJson(const UniValue& value);
    static qint64 satoshisFromJson(const UniValue& value);
    /** What giving away an owner token hands over on X Coin */
    static QStringList XCoinTokenWarnings(const QString& token);

private Q_SLOTS:
    void changed();
    void report();

private:
    ClientModel* clientModel;
    WalletModel* walletModel;
    AssetWorker* worker;    //!< for what the user asks for
    AssetWorker* reader;    //!< for the lists
    QTimer* reportTimer;
    bool fReload;

    mutable AssetFeatureStatus cachedStatus;
    int nCachedHeight;
    bool fCachedP2SH;
    QList<OfferView> cachedOffers;
    QList<HTLCView> cachedHTLCs;
    QList<TradeAmount> cachedAssets;

    CWallet* wallet() const;
    void startReport();
};

#endif // RAVEN_QT_CORETRADEBACKEND_H
