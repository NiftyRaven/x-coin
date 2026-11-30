// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_WALLETVIEW_H
#define RAVEN_QT_WALLETVIEW_H

#include "amount.h"

#include <QStackedWidget>
#include <QStringList>

class RavenGUI;
class ClientModel;
class OverviewPage;
class PlatformStyle;
class ReceiveCoinsDialog;
class SendCoinsDialog;
class SendCoinsRecipient;
class TransactionView;
class WalletModel;
class AddressBookPage;
class AssetsDialog;
class CreateAssetDialog;
class ReissueAssetDialog;
class RestrictedAssetsDialog;
class XHome;
class XReceive;
class XSend;
class XRewardShare;
class XRewardDividend;
class XNodePage;
class XSwap;
class CoreMessagingBackend;
class MessagingPage;

QT_BEGIN_NAMESPACE
class QModelIndex;
class QProgressDialog;
class QScrollArea;
QT_END_NAMESPACE

/*
  WalletView class. This class represents the view to a single wallet.
  It was added to support multiple wallet functionality. Each wallet gets its own WalletView instance.
  It communicates with both the client and the wallet models to give the user an up-to-date view of the
  current core state.
*/
class WalletView : public QStackedWidget
{
    Q_OBJECT

public:
    explicit WalletView(const PlatformStyle *platformStyle, QWidget *parent);
    ~WalletView();

    void setRavenGUI(RavenGUI *gui);
    /** Set the client model.
        The client model represents the part of the core that communicates with the P2P network, and is wallet-agnostic.
    */
    void setClientModel(ClientModel *clientModel);
    /** Set the wallet model.
        The wallet model represents a raven wallet, and offers access to the list of transactions, address book and sending
        functionality.
    */
    void setWalletModel(WalletModel *walletModel);

    bool handlePaymentRequest(const SendCoinsRecipient& recipient);

    void showOutOfSyncWarning(bool fShow);

    WalletModel* getWalletModel() const { return walletModel; }
    /** Run a wallet/node RPC from a button (no terminal). */
    QString callRpc(const QString& method, const QStringList& args = QStringList()) const;
    /** Turn callRpc JSON into a short user-facing string. *ok is false on RPC error. */
    static QString humanRpc(const QString& raw, bool* ok = 0);

private:
    ClientModel *clientModel;
    WalletModel *walletModel;

    OverviewPage *overviewPage;
    QScrollArea *overviewScroll;
    QWidget *transactionsPage;
    ReceiveCoinsDialog *receiveCoinsPage;
    SendCoinsDialog *sendCoinsPage;
    AddressBookPage *usedSendingAddressesPage;
    AddressBookPage *usedReceivingAddressesPage;

    TransactionView *transactionView;

    QProgressDialog *progressDialog;
    const PlatformStyle *platformStyle;


    /** XCOIN START */
    AssetsDialog *assetsPage;
    CreateAssetDialog *createAssetsPage;
    ReissueAssetDialog *manageAssetsPage;
    RestrictedAssetsDialog *restrictedAssetsPage;
    XHome *xHome;
    XReceive *xReceive;
    XSend *xSend;
    XRewardShare *xRewardShare;
    XRewardDividend *xRewardDividend;
    XNodePage *xNodePage;
    XSwap *xSwap;
    CoreMessagingBackend *messagingBackend;
    MessagingPage *messagingPage;
    /** XCOIN END */

public Q_SLOTS:
    /** Switch to home (Sign in with X) page */
    void gotoOverviewPage();
    /** Legacy balances overview */
    void gotoBalancesPage();
    /** Switch to history (transactions) page */
    void gotoHistoryPage();
    /** Switch to receive coins page */
    void gotoReceiveCoinsPage();
    /** Switch to send coins page */
    void gotoSendCoinsPage(QString addr = "");
    /** Clear recipient, amount, and coin-control draft on every send surface. */
    void clearSendDrafts();

    /** Show Sign/Verify Message dialog and switch to sign message tab */
    void gotoSignMessageTab(QString addr = "");
    /** Show Sign/Verify Message dialog and switch to verify message tab */
    void gotoVerifyMessageTab(QString addr = "");

    /** Show incoming transaction notification for new transactions.

        The new items are those between start and end inclusive, under the given parent item.
    */
    void processNewTransaction(const QModelIndex& parent, int start, int end);
    /** Encrypt the wallet */
    void encryptWallet(bool status);
    /** Backup the wallet */
    void backupWallet();
    /** Change encrypted wallet passphrase */
    void changePassphrase();
    /** Ask for passphrase to unlock wallet temporarily */
    void unlockWallet();

    /** Show 12-words */
    void getMyWords();

    /** Show used sending addresses */
    void usedSendingAddresses();
    /** Show used receiving addresses */
    void usedReceivingAddresses();

    /** Re-emit encryption status signal */
    void updateEncryptionStatus();

    /** Show progress dialog e.g. for rescan */
    void showProgress(const QString &title, int nProgress);

    /** User has requested more information about the out of sync state */
    void requestedSyncWarningInfo();


    /** XCOIN START */
    /** Switch to assets page */

    void gotoAssetsPage();
    void gotoCreateAssetsPage();
    void gotoManageAssetsPage();
    void gotoRestrictedAssetsPage();
    void gotoLotterySharePage();
    void gotoAssetDividendPage();
    void gotoMyNodePage();
    void gotoSwapPage();

    /** Switch to the messages and channels page */
    void gotoMessagingPage();

    /** XCOIN END */

Q_SIGNALS:
    /** Number of unread messages on message channels */
    void unreadMessagesChanged(int count);
    /** Signal that we want to show the main window */
    void showNormalIfMinimized();
    /**  Fired when a message should be reported to the user */
    void message(const QString &title, const QString &message, unsigned int style);
    /** Encryption status of wallet changed */
    void encryptionStatusChanged(int status);
    /** HD-Enabled status of wallet changed (only possible during startup) */
    void hdEnabledStatusChanged(int hdEnabled);
    /** Notify that a new transaction appeared */
    void incomingTransaction(const QString& date, int unit, const CAmount& amount, const QString& type, const QString& address, const QString& label, const QString& assetName);
    /** Mature lottery payout. The GUI decides whether a desktop notification is allowed. */
    void lotteryPaid(const QString& summary);
    /** Notify that the out of sync warning icon has been pressed */
    void outOfSyncWarningClicked();
    /** Show the assets GUI */
    void checkAssets();
};

#endif // RAVEN_QT_WALLETVIEW_H
