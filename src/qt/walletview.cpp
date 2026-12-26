// Copyright (c) 2011-2016 The Bitcoin Core developers
// Copyright (c) 2017-2021 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "walletview.h"
#include "corepsbtbackend.h"
#include "coreaddresslistbackend.h"
#include "corecall.h"
#include "watchonlydialog.h"

#include "addressbookpage.h"
#include "askpassphrasedialog.h"
#include "ravengui.h"
#include "clientmodel.h"
#include "guiutil.h"
#include "optionsmodel.h"
#include "overviewpage.h"
#include "platformstyle.h"
#include "receivecoinsdialog.h"
#include "sendcoinsdialog.h"
#include "signverifymessagedialog.h"
#include "transactiontablemodel.h"
#include "assettablemodel.h"
#include "transactionview.h"
#include "walletmodel.h"
#include "assetsdialog.h"
#include "createassetdialog.h"
#include "reissueassetdialog.h"
#include "restrictedassetsdialog.h"
#include "xhome.h"
#include "xreceive.h"
#include "xsend.h"
#include "coincontroldialog.h"
#include "wallet/coincontrol.h"
#include "xrewardshare.h"
#include "xrewarddividend.h"
#include "xnodepage.h"
#include "xswap.h"
#include "rpcconsole.h"
#include <validation.h>
#include <univalue.h>

#include "ui_interface.h"

#include <QAction>
#include <QActionGroup>
#include <QFileDialog>
#include <QScrollArea>
#include <QSizePolicy>
#include <QHBoxLayout>
#include <QProgressDialog>
#include <QPushButton>
#include <QVBoxLayout>


WalletView::WalletView(const PlatformStyle *_platformStyle, QWidget *parent):
    QStackedWidget(parent),
    clientModel(0),
    walletModel(0),
    platformStyle(_platformStyle)
{
    // Create tabs
    overviewPage = new OverviewPage(platformStyle);
    overviewPage->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    overviewScroll = new QScrollArea(this);
    overviewScroll->setObjectName(QStringLiteral("overviewScroll"));
    overviewScroll->setFrameShape(QFrame::NoFrame);
    overviewScroll->setWidgetResizable(true);
    overviewScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    overviewScroll->setWidget(overviewPage);

    transactionsPage = new QWidget(this);
    QVBoxLayout *vbox = new QVBoxLayout();
    QHBoxLayout *hbox_buttons = new QHBoxLayout();
    transactionView = new TransactionView(platformStyle, this);
    vbox->addWidget(transactionView);
    QPushButton *exportButton = new QPushButton(tr("&Export"), this);
    exportButton->setToolTip(tr("Export the data in the current tab to a file"));
    if (platformStyle->getImagesOnButtons()) {
        exportButton->setIcon(platformStyle->SingleColorIcon(":/icons/export"));
    }
    hbox_buttons->addStretch();
    hbox_buttons->addWidget(exportButton);
    vbox->addLayout(hbox_buttons);
    transactionsPage->setLayout(vbox);
    receiveCoinsPage = new ReceiveCoinsDialog(platformStyle);
    sendCoinsPage = new SendCoinsDialog(platformStyle);

    assetsPage = new AssetsDialog(platformStyle);
    createAssetsPage = new CreateAssetDialog(platformStyle);
    manageAssetsPage = new ReissueAssetDialog(platformStyle);
    restrictedAssetsPage = new RestrictedAssetsDialog(platformStyle);
    xHome = new XHome(this);
    xReceive = new XReceive(this);
    xSend = new XSend(this, platformStyle);
    xRewardShare = new XRewardShare(this);
    xRewardDividend = new XRewardDividend(this);
    xNodePage = new XNodePage(this);
    xSwap = new XSwap(this);

    usedSendingAddressesPage = new AddressBookPage(platformStyle, AddressBookPage::ForEditing, AddressBookPage::SendingTab, this);
    usedReceivingAddressesPage = new AddressBookPage(platformStyle, AddressBookPage::ForEditing, AddressBookPage::ReceivingTab, this);

    addWidget(xHome);
    addWidget(xReceive);
    addWidget(xSend);
    addWidget(overviewScroll);
    addWidget(transactionsPage);
    addWidget(receiveCoinsPage);
    addWidget(sendCoinsPage);

    /** XCOIN START */
    addWidget(assetsPage);
    addWidget(createAssetsPage);
    addWidget(manageAssetsPage);
    addWidget(restrictedAssetsPage);
    addWidget(xRewardShare);
    addWidget(xRewardDividend);
    addWidget(xNodePage);
    addWidget(xSwap);
    /** XCOIN END */

    // Clicking on a transaction on the overview pre-selects the transaction on the transaction history page
    connect(overviewPage, SIGNAL(transactionClicked(QModelIndex)), transactionView, SLOT(focusTransaction(QModelIndex)));
    connect(overviewPage, SIGNAL(outOfSyncWarningClicked()), this, SLOT(requestedSyncWarningInfo()));

    // Double-clicking on a transaction on the transaction history page shows details
    connect(transactionView, SIGNAL(doubleClicked(QModelIndex)), transactionView, SLOT(showDetails()));

    // Clicking on "Export" allows to export the transaction list
    connect(exportButton, SIGNAL(clicked()), transactionView, SLOT(exportClicked()));

    // Pass through messages from sendCoinsPage
    connect(sendCoinsPage, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));
    // Pass through messages from transactionView
    connect(transactionView, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));

    /** XCOIN START */
    connect(assetsPage, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));
    connect(createAssetsPage, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));
    connect(manageAssetsPage, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));
    connect(restrictedAssetsPage, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));
    connect(overviewPage, SIGNAL(assetSendClicked(QModelIndex)), assetsPage, SLOT(focusAsset(QModelIndex)));
    connect(overviewPage, SIGNAL(assetIssueSubClicked(QModelIndex)), createAssetsPage, SLOT(focusSubAsset(QModelIndex)));
    connect(overviewPage, SIGNAL(assetIssueUniqueClicked(QModelIndex)), createAssetsPage, SLOT(focusUniqueAsset(QModelIndex)));
    connect(overviewPage, SIGNAL(assetReissueClicked(QModelIndex)), manageAssetsPage, SLOT(focusReissueAsset(QModelIndex)));
    connect(xHome, SIGNAL(gotoReceive()), this, SLOT(gotoReceiveCoinsPage()));
    connect(xHome, SIGNAL(gotoSend()), this, SLOT(gotoSendCoinsPage()));
    connect(xHome, SIGNAL(gotoActivity()), this, SLOT(gotoHistoryPage()));
    connect(xHome, SIGNAL(gotoAssets()), this, SLOT(gotoAssetsPage()));
    connect(xHome, SIGNAL(gotoCreateSub(QString)), createAssetsPage, SLOT(focusCreateSub(QString)));
    connect(xHome, SIGNAL(gotoCreateUnique(QString)), createAssetsPage, SLOT(focusCreateUnique(QString)));
    connect(xHome, SIGNAL(gotoCreateSub(QString)), this, SLOT(gotoCreateAssetsPage()));
    connect(xHome, SIGNAL(gotoCreateUnique(QString)), this, SLOT(gotoCreateAssetsPage()));
    /** RNV END */
}

WalletView::~WalletView()
{
}

void WalletView::setRavenGUI(RavenGUI *gui)
{
    if (gui)
    {
        // Clicking on a transaction on the overview page simply sends you to transaction history page
        connect(overviewPage, SIGNAL(transactionClicked(QModelIndex)), gui, SLOT(gotoHistoryPage()));

        // Clicking on a asset menu item Send
        connect(overviewPage, SIGNAL(assetSendClicked(QModelIndex)), gui, SLOT(gotoAssetsPage()));

        // Clicking on a asset menu item Issue Sub
        connect(overviewPage, SIGNAL(assetIssueSubClicked(QModelIndex)), gui, SLOT(gotoCreateAssetsPage()));

        // Clicking on a asset menu item Issue Unique
        connect(overviewPage, SIGNAL(assetIssueUniqueClicked(QModelIndex)), gui, SLOT(gotoCreateAssetsPage()));

        connect(xHome, SIGNAL(gotoCreateSub(QString)), gui, SLOT(gotoCreateAssetsPage()));
        connect(xHome, SIGNAL(gotoCreateUnique(QString)), gui, SLOT(gotoCreateAssetsPage()));

        // Clicking on a asset menu item Reissue
        connect(overviewPage, SIGNAL(assetReissueClicked(QModelIndex)), gui, SLOT(gotoManageAssetsPage()));

        // Receive and report messages
        connect(this, SIGNAL(message(QString,QString,unsigned int)), gui, SLOT(message(QString,QString,unsigned int)));

        // Pass through encryption status changed signals
        connect(this, SIGNAL(encryptionStatusChanged(int)), gui, SLOT(setEncryptionStatus(int)));

        // Pass through transaction notifications
        connect(this, SIGNAL(incomingTransaction(QString,int,CAmount,QString,QString,QString,QString)), gui, SLOT(incomingTransaction(QString,int,CAmount,QString,QString,QString,QString)));
        connect(overviewPage, SIGNAL(lotteryPaid(QString)), this, SIGNAL(lotteryPaid(QString)));
        connect(this, SIGNAL(lotteryPaid(QString)), gui, SLOT(lotteryPaid(QString)));

        // Connect HD enabled state signal 
        connect(this, SIGNAL(hdEnabledStatusChanged(int)), gui, SLOT(setHDStatus(int)));

        // Pass through checkAssets calls to the GUI
        connect(this, SIGNAL(checkAssets()), gui, SLOT(checkAssets()));
    }
}

void WalletView::setClientModel(ClientModel *_clientModel)
{
    this->clientModel = _clientModel;

    overviewPage->setClientModel(_clientModel);
    sendCoinsPage->setClientModel(_clientModel);
    xHome->setClientModel(_clientModel);
    if (xNodePage)
        xNodePage->setClientModel(_clientModel);
}

void WalletView::setWalletModel(WalletModel *_walletModel)
{
    this->walletModel = _walletModel;

    // Put transaction list in tabs
    transactionView->setModel(_walletModel);
    overviewPage->setWalletModel(_walletModel);
    receiveCoinsPage->setModel(_walletModel);
    sendCoinsPage->setModel(_walletModel);
    xHome->setWalletModel(_walletModel);
    xReceive->setWalletModel(_walletModel);
    xSend->setWalletModel(_walletModel);
    if (xSwap)
        xSwap->setWalletModel(_walletModel);
    usedReceivingAddressesPage->setModel(_walletModel ? _walletModel->getAddressTableModel() : nullptr);
    usedSendingAddressesPage->setModel(_walletModel ? _walletModel->getAddressTableModel() : nullptr);

    /** XCOIN START */
    assetsPage->setModel(_walletModel);
    createAssetsPage->setModel(_walletModel);
    manageAssetsPage->setModel(_walletModel);
    restrictedAssetsPage->setModel(_walletModel);

    if (_walletModel)
    {
        // Receive and pass through messages from wallet model
        connect(_walletModel, SIGNAL(message(QString,QString,unsigned int)), this, SIGNAL(message(QString,QString,unsigned int)));

        // Handle changes in encryption status
        connect(_walletModel, SIGNAL(encryptionStatusChanged(int)), this, SIGNAL(encryptionStatusChanged(int)));
        updateEncryptionStatus();

        // update HD status
        Q_EMIT hdEnabledStatusChanged(_walletModel->hd44Enabled() ? RavenGUI::HD44_ENABLED : _walletModel->hdEnabled() ? RavenGUI::HD_ENABLED : RavenGUI::HD_DISABLED);

        // Balloon pop-up for new transaction
        connect(_walletModel->getTransactionTableModel(), SIGNAL(rowsInserted(QModelIndex,int,int)),
                this, SLOT(processNewTransaction(QModelIndex,int,int)));

        // Ask for passphrase if needed
        connect(_walletModel, SIGNAL(requireUnlock()), this, SLOT(unlockWallet()));

        // Show progress dialog
        connect(_walletModel, SIGNAL(showProgress(QString,int)), this, SLOT(showProgress(QString,int)));
    }
}

void WalletView::processNewTransaction(const QModelIndex& parent, int start, int end)
{
    // Prevent balloon-spam when initial block download is in progress
    if (!walletModel || !clientModel || clientModel->inInitialBlockDownload())
        return;

    TransactionTableModel *ttm = walletModel->getTransactionTableModel();
    if (!ttm || ttm->processingQueuedTransactions())
        return;

    /** XCOIN START */
    // With the addition of asset transactions, there can be multiple transaction that need notifications
    // so we need to loop through all new transaction that were added to the transaction table and display
    // notifications for each individual transaction
    QString assetName = "";
    for (int i = start; i <= end; i++) {
        QString date = ttm->index(i, TransactionTableModel::Date, parent).data().toString();
        qint64 amount = ttm->index(i, TransactionTableModel::Amount, parent).data(Qt::EditRole).toULongLong();
        QString type = ttm->index(i, TransactionTableModel::Type, parent).data().toString();
        QModelIndex index = ttm->index(i, 0, parent);
        QString address = ttm->data(index, TransactionTableModel::AddressRole).toString();
        QString label = ttm->data(index, TransactionTableModel::LabelRole).toString();
        assetName = ttm->data(index, TransactionTableModel::AssetNameRole).toString();

        Q_EMIT incomingTransaction(date, walletModel->getOptionsModel()->getDisplayUnit(), amount, type, address, label,
                                   assetName);
    }
    /** XCOIN END */

    /** Everytime we get an new transaction. We should check to see if assets are enabled or not */
    overviewPage->showAssets();
    transactionView->showAssets();
    Q_EMIT checkAssets();
    if (xHome)
        xHome->refresh();

    assetsPage->processNewTransaction();
    createAssetsPage->updateAssetList();
    manageAssetsPage->updateAssetsList();

}

void WalletView::gotoOverviewPage()
{
    if (xHome)
        xHome->refresh();
    setCurrentWidget(xHome);
    Q_EMIT checkAssets();
}

void WalletView::gotoBalancesPage()
{
    setCurrentWidget(overviewScroll);
    Q_EMIT checkAssets();
}

void WalletView::gotoHistoryPage()
{
    setCurrentWidget(transactionsPage);
}

void WalletView::gotoReceiveCoinsPage()
{
    if (xReceive)
        xReceive->refresh();
    setCurrentWidget(xReceive);
}

void WalletView::gotoSendCoinsPage(QString addr)
{
    if (xSend) {
        if (!addr.isEmpty())
            xSend->setAddress(addr);
        xSend->refresh();
    }
    setCurrentWidget(xSend);

    if (!addr.isEmpty())
        sendCoinsPage->setAddress(addr);
}

void WalletView::clearSendDrafts()
{
    if (CoinControlDialog::coinControl)
        CoinControlDialog::coinControl->UnSelectAll();
    if (xSend)
        xSend->clearForm();
    if (overviewPage)
        overviewPage->clearSendForm();
    if (sendCoinsPage)
        sendCoinsPage->clear();
}

void WalletView::gotoSignMessageTab(QString addr)
{
    // calls show() in showTab_SM()
    SignVerifyMessageDialog *signVerifyMessageDialog = new SignVerifyMessageDialog(platformStyle, this);
    signVerifyMessageDialog->setAttribute(Qt::WA_DeleteOnClose);
    signVerifyMessageDialog->setModel(walletModel);
    signVerifyMessageDialog->showTab_SM(true);

    if (!addr.isEmpty())
        signVerifyMessageDialog->setAddress_SM(addr);
}

void WalletView::gotoVerifyMessageTab(QString addr)
{
    // calls show() in showTab_VM()
    SignVerifyMessageDialog *signVerifyMessageDialog = new SignVerifyMessageDialog(platformStyle, this);
    signVerifyMessageDialog->setAttribute(Qt::WA_DeleteOnClose);
    signVerifyMessageDialog->setModel(walletModel);
    signVerifyMessageDialog->showTab_VM(true);

    if (!addr.isEmpty())
        signVerifyMessageDialog->setAddress_VM(addr);
}

bool WalletView::handlePaymentRequest(const SendCoinsRecipient& recipient)
{
    return sendCoinsPage->handlePaymentRequest(recipient);
}

void WalletView::showOutOfSyncWarning(bool fShow)
{
    overviewPage->showOutOfSyncWarning(fShow);
}

void WalletView::updateEncryptionStatus()
{
    Q_EMIT encryptionStatusChanged(walletModel->getEncryptionStatus());
}

void WalletView::encryptWallet(bool status)
{
    if(!walletModel)
        return;
    AskPassphraseDialog dlg(status ? AskPassphraseDialog::Encrypt : AskPassphraseDialog::Decrypt, this);
    dlg.setModel(walletModel);
    dlg.exec();

    updateEncryptionStatus();
}

void WalletView::backupWallet()
{
    QString filename = GUIUtil::getSaveFileName(this,
        tr("Backup Wallet"), QString(),
        tr("Wallet Data (*.dat)"), nullptr);

    if (filename.isEmpty())
        return;

    if (!walletModel->backupWallet(filename)) {
        Q_EMIT message(tr("Backup Failed"), tr("There was an error trying to save the wallet data to %1.").arg(filename),
            CClientUIInterface::MSG_ERROR);
        }
    else {
        Q_EMIT message(tr("Backup Successful"), tr("The wallet data was successfully saved to %1.").arg(filename),
            CClientUIInterface::MSG_INFORMATION);
    }
}

void WalletView::changePassphrase()
{
    AskPassphraseDialog dlg(AskPassphraseDialog::ChangePass, this);
    dlg.setModel(walletModel);
    dlg.exec();
}

void WalletView::unlockWallet()
{
    if(!walletModel)
        return;
    // Unlock wallet when requested by wallet model
    if (walletModel->getEncryptionStatus() == WalletModel::Locked)
    {
        AskPassphraseDialog dlg(AskPassphraseDialog::Unlock, this);
        dlg.setModel(walletModel);
        dlg.exec();
    }
}
void WalletView::getMyWords()
{
    // Create the box and set the default text.
    QMessageBox box;
    box.setWindowTitle(tr("Recovery information. (Will close after 5 min)"));
    box.setText(tr("No words available."));
    box.setStandardButtons(QMessageBox::Close);
    box.button(QMessageBox::Close)->animateClick(300000);

    // Check for HD-wallet and set text if not HD-wallet.
    if(!walletModel->hd44Enabled())
        box.setText(tr("This wallet is not a HD wallet, words not supported."));

    // Unlock wallet requested by wallet model
    WalletView::unlockWallet();

    // Make sure wallet is unlocked before trying to fetch the words.
    // When unlocked, set the text to 12words and passphrase.
    if (walletModel->getEncryptionStatus() != WalletModel::Locked)
        box.setText(walletModel->getMyWords());

    // Show the box
    box.exec();
}

void WalletView::usedSendingAddresses()
{
    if(!walletModel)
        return;

    usedSendingAddressesPage->show();
    usedSendingAddressesPage->raise();
    usedSendingAddressesPage->activateWindow();
}

void WalletView::usedReceivingAddresses()
{
    if(!walletModel)
        return;

    usedReceivingAddressesPage->show();
    usedReceivingAddressesPage->raise();
    usedReceivingAddressesPage->activateWindow();
}

void WalletView::showProgress(const QString &title, int nProgress)
{
    if (nProgress == 0)
    {
        progressDialog = new QProgressDialog(title, "", 0, 100);
        progressDialog->setWindowModality(Qt::ApplicationModal);
        progressDialog->setMinimumDuration(0);
        progressDialog->setCancelButton(0);
        progressDialog->setAutoClose(false);
        progressDialog->setValue(0);
        GUIUtil::styleDarkProgressDialog(progressDialog);
    }
    else if (nProgress == 100)
    {
        if (progressDialog)
        {
            progressDialog->close();
            progressDialog->deleteLater();
        }
    }
    else if (progressDialog)
        progressDialog->setValue(nProgress);
}

void WalletView::requestedSyncWarningInfo()
{
    Q_EMIT outOfSyncWarningClicked();
}

bool fFirstVisit = true;
/** XCOIN START */
void WalletView::gotoAssetsPage()
{
    if (fFirstVisit){
        fFirstVisit = false;
        assetsPage->handleFirstSelection();
    }
    setCurrentWidget(assetsPage);
    assetsPage->focusAssetListBox();
}

void WalletView::gotoCreateAssetsPage()
{
    setCurrentWidget(createAssetsPage);
}

void WalletView::gotoManageAssetsPage()
{
    setCurrentWidget(manageAssetsPage);
}

void WalletView::gotoRestrictedAssetsPage()
{
    setCurrentWidget(restrictedAssetsPage);
}

void WalletView::gotoLotterySharePage()
{
    if (xRewardShare)
        xRewardShare->refresh();
    setCurrentWidget(xRewardShare);
}

void WalletView::gotoAssetDividendPage()
{
    if (xRewardDividend)
        xRewardDividend->refresh();
    setCurrentWidget(xRewardDividend);
}

void WalletView::gotoMyNodePage()
{
    if (xNodePage)
        xNodePage->refresh();
    setCurrentWidget(xNodePage);
}

void WalletView::gotoSwapPage()
{
    if (xSwap)
        xSwap->refresh();
    setCurrentWidget(xSwap);
}

static QString wrapRpcError(const std::string& message)
{
    UniValue inner(UniValue::VOBJ);
    inner.pushKV("message", message);
    UniValue wrap(UniValue::VOBJ);
    wrap.pushKV("error", inner);
    return QString::fromStdString(wrap.write());
}

QString WalletView::humanRpc(const QString& raw, bool* ok)
{
    if (ok)
        *ok = false;
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        if (ok)
            *ok = true;
        return QString();
    }
    UniValue u;
    if (!u.read(trimmed.toStdString())) {
        return trimmed.length() > 240 ? trimmed.left(240) + QStringLiteral("…") : trimmed;
    }
    if (u.isObject() && u.exists("error")) {
        const UniValue& e = u["error"];
        QString msg;
        if (e.isObject() && e.exists("message"))
            msg = QString::fromStdString(e["message"].getValStr());
        else if (e.isStr())
            msg = QString::fromStdString(e.get_str());
        else
            msg = QString::fromStdString(e.write());
        if (msg.isEmpty())
            msg = QStringLiteral("Request failed.");
        return msg;
    }
    if (u.isObject() && u.exists("code") && u.exists("message"))
        return QString::fromStdString(u["message"].getValStr());
    if (ok)
        *ok = true;
    if (u.isStr())
        return QString::fromStdString(u.get_str());
    if (u.isNum())
        return QString::fromStdString(u.getValStr());
    if (u.isObject() && u.exists("txid"))
        return QString::fromStdString(u["txid"].getValStr());
    QString compact = QString::fromStdString(u.write());
    if (compact.size() > 280)
        compact = compact.left(240) + QStringLiteral("…");
    return compact;
}

QString WalletView::callRpc(const QString& method, const QStringList& args) const
{
    std::string cmd = method.toStdString();
    for (int i = 0; i < args.size(); ++i) {
        const QString a = args.at(i);
        cmd += " ";
        if (a.startsWith("[") || a.startsWith("{"))
            cmd += a.toStdString();
        else {
            QString q = a;
            q.replace("\\", "\\\\");
            q.replace("\"", "\\\"");
            cmd += "\"";
            cmd += q.toStdString();
            cmd += "\"";
        }
    }
    std::string result;
    try {
        RPCConsole::RPCExecuteCommandLine(result, cmd);
    } catch (const UniValue& e) {
        if (e.isObject() && e.exists("message"))
            return wrapRpcError(e["message"].getValStr());
        if (e.isStr())
            return wrapRpcError(e.get_str());
        return wrapRpcError(e.write());
    } catch (const std::exception& e) {
        return wrapRpcError(e.what());
    }
    return QString::fromStdString(result);
}
/** XCOIN END */

void WalletView::showPsbtDialog(const QString& psbt)
{
    OpenPsbtDialog(platformStyle, walletModel, this, psbt);
}

void WalletView::showAddressList()
{
    OpenAddressListDialog(platformStyle, walletModel, this);
}

void WalletView::showWatchOnly()
{
    WatchOnlyDialog* dialog = new WatchOnlyDialog(platformStyle, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    CWallet* wallet = walletModel ? walletModel->getWallet() : nullptr;
    CoreAddressListBackend* addresses = new CoreAddressListBackend(wallet);
    CoreWatchOnlyBackend* backend = new CoreWatchOnlyBackend(addresses, CoreCallerFor(wallet));
    connect(dialog, &QObject::destroyed, [addresses, backend]() { delete backend; delete addresses; });
    WalletModel* model = walletModel;
    dialog->setCoinFormatter([model](qint64 amount) { return FormatCoins(model, amount); });
    dialog->setBackend(backend);
    if (walletModel)
        connect(walletModel, SIGNAL(balanceChanged(CAmount, CAmount, CAmount, CAmount, CAmount, CAmount)), dialog, SLOT(refresh()));
    dialog->show();
}
