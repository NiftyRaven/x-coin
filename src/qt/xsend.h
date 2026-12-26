// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef RAVEN_QT_XSEND_H
#define RAVEN_QT_XSEND_H

#include <QWidget>
#include <QList>
#include <QString>

struct PsbtFunding;
struct PsbtRecipient;

class PlatformStyle;
class WalletModel;
class WalletView;

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;

/** Send: @handle or X address, amount, confirm, Send. */
class XSend : public QWidget
{
    Q_OBJECT

public:
    explicit XSend(WalletView* walletView, const PlatformStyle* platformStyle, QWidget* parent = 0);
    void setWalletModel(WalletModel* walletModel);
    void setAddress(const QString& addr);
    void refresh();
    /** Drop recipient, amount, and coin-control draft. */
    void clearForm();

private Q_SLOTS:
    void onSend();
    void onPaste();
    void onChooseCoins();
    void onCoinControlToggled(bool checked);
    void syncCoinControl();
    void onDestinationEdited();
    void onSendAll();
    void onConsolidate();
    void onResolveToggled(bool checked);
    /** The payment as a PSBT that is not signed, for an offline wallet or other signers */
    void onCreateUnsigned();

public:
    /** What Create unsigned asks the wallet for, from the form; false with the reason when the form is not complete */
    bool unsignedRequest(QList<PsbtRecipient>& recipients, PsbtFunding& funding, QString& error) const;

private:
    void applyTheme();

    WalletView* walletView;
    const PlatformStyle* platformStyle;
    WalletModel* walletModel;
    QLineEdit* addrEdit;
    QLineEdit* amountEdit;
    QCheckBox* coinControlCheck;
    QPushButton* chooseCoinsBtn;
    QLabel* coinSummary;
    QLabel* tagLabel;
    QLabel* statusLabel;
    QLabel* balanceLabel;
    QLabel* handlePreview;
    QCheckBox* resolveCheck;
};

#endif // RAVEN_QT_XSEND_H
