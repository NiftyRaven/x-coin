// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_TRADEPAGE_H
#define RAVEN_QT_TRADEPAGE_H

#include "assetpage.h"
#include "tradebackend.h"

#include <memory>

class AssetListModel;

QT_BEGIN_NAMESPACE
class QCheckBox;
class QComboBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTimer;
QT_END_NAMESPACE

/**
 * Trade: offers (signed partial transactions that anybody can complete) and HTLC swaps, without anybody in the middle.
 * docs/proposals/asset-offers.md. Every preview is the core's own dry run, so what is shown is what is sent.
 */
class TradePage : public AssetPage
{
    Q_OBJECT

public:
    enum Tab {
        TAB_CREATE,
        TAB_TAKE,
        TAB_MINE,
        TAB_SWAP
    };

    explicit TradePage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    void setBackend(TradeBackend* backend);
    void showTab(int index);

    /** Seconds until a confirmation can be accepted; 0 in tests */
    int confirmDelay;
    /** Where files are saved and read; asks if empty (tests set it) */
    QString fileForTests;

    /** An amount with the name of what it is */
    QString amountText(const TradeAmount& amount) const;
    /** Lines that say exactly what leaves this wallet and what arrives */
    QStringList takeLines(const OfferTake& take) const;
    QStringList offerLines(const OfferView& offer, bool fTaker) const;
    /** Time until a refund opens, in words */
    QString refundText(const HTLCView& htlc) const;
    /** The QR code of a text, empty if it is too long for one or QR codes are not built in */
    static QImage qrImage(const QString& text);

Q_SIGNALS:
    void assetDetailsRequested(const QString& asset);

private Q_SLOTS:
    void updateStatus();
    void reload();
    void updateCreate();
    void previewCreate();
    void createOffer();
    void onCreated(const OfferRequest& request, const OfferCreated& result, bool fDryRun, const QString& error);
    void checkOffer();
    void previewTake();
    void takeOffer();
    void loadOfferFile();
    void onDecoded(const OfferView& offer, const QString& error);
    void onTaken(const OfferTake& take, bool fDryRun, const QString& error);
    void updateMine();
    void cancelSelected();
    void cancelExpired();
    void onCancelled(const QString& what, const QStringList& outpoints, const QString& txid, qint64 fee, bool fDryRun, const QString& error);
    void newKey();
    void previewHTLC();
    void createHTLC();
    void onHTLCCreated(const HTLCRequest& request, const HTLCCreated& result, bool fDryRun, const QString& error);
    void lookUpHTLC();
    void onHTLCDecoded(const HTLCView& htlc, const QString& error);
    void updateSwap();
    void claimSelected();
    void refundSelected();
    void onHTLCSpent(const QString& script, bool fRefund, const QString& txid, qint64 fee, bool fDryRun, const QString& error);
    void tick();

private:
    TradeBackend* backend;

    // Create
    QComboBox* giveAsset;
    QLineEdit* giveQuantity;
    QLineEdit* wantAsset;
    QLineEdit* wantQuantity;
    QSpinBox* expiryBlocks;
    QSpinBox* parts;
    QLineEdit* createAddress;
    QLineEdit* createLabel;
    QCheckBox* allowOwnerGive;
    QLabel* createPreview;
    QPushButton* buttonPreviewCreate;
    QPushButton* buttonCreate;
    QPlainTextEdit* createdText;
    QPushButton* buttonCopyCreated;
    QPushButton* buttonSaveCreated;
    QPushButton* buttonQrCreated;
    OfferRequest previewedCreate;
    bool fCreatePreviewed;

    // Take
    QPlainTextEdit* takeText;
    QPushButton* buttonLoadOffer;
    QPushButton* buttonCheckOffer;
    QLabel* takeDetails;
    QLineEdit* takeAddress;
    QCheckBox* allowOwnerTake;
    QPushButton* buttonPreviewTake;
    QPushButton* buttonTake;
    OfferView checkedOffer;
    OfferTake previewedTake;
    bool fTakePreviewed;

    // My offers
    AssetListModel* offerModel;
    AssetTableView* offerView;
    QCheckBox* showClosed;
    QLabel* offerDetails;
    QPushButton* buttonCopyOffer;
    QPushButton* buttonSaveOffer;
    QPushButton* buttonQrOffer;
    QPushButton* buttonCancelOffer;
    QPushButton* buttonCancelExpired;

    // Swap
    QLineEdit* myPubkey;
    QPushButton* buttonNewKey;
    QLineEdit* htlcRecipient;
    QLineEdit* htlcHash;
    QComboBox* htlcTemplate;
    QSpinBox* htlcBlocks;
    QComboBox* htlcAsset;
    QLineEdit* htlcQuantity;
    QLineEdit* htlcCoins;
    QFormLayout* htlcForm;
    QLabel* htlcCoinsOnly;  //!< says that a contract locks coins only, where assets can't be held by a script hash
    QLabel* htlcPreview;
    QPushButton* buttonPreviewHTLC;
    QPushButton* buttonCreateHTLC;
    QLineEdit* htlcLookUp;
    QPushButton* buttonLookUp;
    AssetListModel* htlcModel;
    AssetTableView* htlcView;
    QLabel* htlcDetails;
    QPushButton* buttonClaim;
    QPushButton* buttonRefund;
    QPushButton* buttonCopyContract;
    HTLCRequest previewedHTLC;
    bool fHTLCPreviewed;
    QList<HTLCView> lookedUp;   //!< contracts of others that were looked up, shown with those of the wallet
    QString claimSecret;        //!< the secret typed for a claim, from its preview to the claim itself
    QTimer* timer;
    std::shared_ptr<void> unlock;   //!< keeps the wallet unlocked from a confirmation until its result
    qint64 nListsTime;  //!< when the lists were read, for the countdown of time locks

    QWidget* createCreateTab();
    QWidget* createTakeTab();
    QWidget* createMineTab();
    QWidget* createSwapTab();

    OfferRequest createRequest(QString& error) const;
    HTLCRequest htlcRequest(QString& error) const;
    const OfferView* selectedOffer() const;
    const HTLCView* selectedHTLC() const;
    QList<HTLCView> allHTLCs() const;

    bool confirm(const QString& name, const QString& title, const QString& question);
    void fail(const QString& title, const QString& text);
    void busy();
    void saveText(const QString& text);
    void showQr(const QString& text);
    void showSecret(const QString& secret, const HTLCView& htlc);
};

#endif // RAVEN_QT_TRADEPAGE_H
