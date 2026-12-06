// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_OVERVIEWPAGE_H
#define RAVEN_QT_OVERVIEWPAGE_H

#include "amount.h"

#include <QSortFilterProxyModel>
#include <QWidget>
#include <QMenu>
#include <QLabel>
#include <memory>

class QShowEvent;

class ClientModel;
class TransactionFilterProxy;
class TxViewDelegate;
class PlatformStyle;
class WalletModel;
class AssetFilterProxy;
class XPriceClient;

class QCheckBox;
class QLineEdit;
class QPushButton;

class AssetViewDelegate;

namespace Ui {
    class OverviewPage;
}

QT_BEGIN_NAMESPACE
class QModelIndex;
QT_END_NAMESPACE

/** Overview ("home") page widget */
class OverviewPage : public QWidget
{
    Q_OBJECT

public:
    explicit OverviewPage(const PlatformStyle *platformStyle, QWidget *parent = 0);
    ~OverviewPage();

    void setClientModel(ClientModel *clientModel);
    void setWalletModel(WalletModel *walletModel);
    void showOutOfSyncWarning(bool fShow);
    void showAssets();

    bool eventFilter(QObject *object, QEvent *event);
    void openIPFSForAsset(const QModelIndex &index);
    /** Drop the balances-page recipient, amount, and coin summary. */
    void clearSendForm();

protected:
    void showEvent(QShowEvent* event);

public Q_SLOTS:
            void setBalance(const CAmount& balance, const CAmount& unconfirmedBalance, const CAmount& immatureBalance,
                            const CAmount& watchOnlyBalance, const CAmount& watchUnconfBalance, const CAmount& watchImmatureBalance);

    Q_SIGNALS:
            void transactionClicked(const QModelIndex &index);
    void assetSendClicked(const QModelIndex &index);
    void assetIssueSubClicked(const QModelIndex &index);
    void assetIssueUniqueClicked(const QModelIndex &index);
    void assetReissueClicked(const QModelIndex &index);
    void outOfSyncWarningClicked();
    /** A mature lottery payout this wallet had not announced yet. */
    void lotteryPaid(const QString& summary);

private:
    Ui::OverviewPage *ui;
    ClientModel *clientModel;
    WalletModel *walletModel;
    CAmount currentBalance;
    CAmount currentUnconfirmedBalance;
    CAmount currentImmatureBalance;
    CAmount currentWatchOnlyBalance;
    CAmount currentWatchUnconfBalance;
    CAmount currentWatchImmatureBalance;

    TxViewDelegate *txdelegate;
    std::unique_ptr<TransactionFilterProxy> filter;
    std::unique_ptr<AssetFilterProxy> assetFilter;

    AssetViewDelegate *assetdelegate;
    QMenu *contextMenu;
    QAction *sendAction;
    QAction *issueSub;
    QAction *issueUnique;
    QAction *reissue;
    QAction *openURL;
    QAction *copyHashAction;
    QLabel *lotteryTitle;
    QLabel *lotteryStatus;
    QLabel *lotteryDetail;
    QLabel *usdtLabel;
    QLabel *assetEmpty;
    QLabel *coinSummary;
    QLabel *sendStatus;
    QLabel *identityLabel;
    QLabel *lotteryWins;
    QLabel *handlePreview;
    QLineEdit *sendDest;
    QLineEdit *sendAmount;
    QCheckBox *coinControlCheck;
    QCheckBox *resolveCheck;
    QPushButton *chooseCoinsBtn;
    XPriceClient *priceClient;
    const PlatformStyle *balanceStyle;

private Q_SLOTS:
    void updateDisplayUnit();
    void handleTransactionClicked(const QModelIndex &index);
    void handleAssetRightClicked(const QModelIndex &index);
    void updateAlerts(const QString &warnings);
    void updateWatchOnlyLabels(bool showWatchOnly);
    void handleOutOfSyncWarningClicks();
    void assetSearchChanged();
    void updateLottery();
    void updateUsdt();
    void updateAssetEmpty();
    void onBalanceSend();
    void onChooseCoins();
    void onCoinControlToggled(bool checked);
    void syncCoinControl();
    void onDestinationEdited();
    void onSendAll();
    void onConsolidate();
    void onResolveToggled(bool checked);
    void refreshIdentity();
    void refreshLotteryWins();

    void applyChrome();
    void buildSendCard();
};

#endif // RAVEN_QT_OVERVIEWPAGE_H
