// Copyright (c) 2026 The X Coin developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "xcoinsend.h"

#include "coincontroldialog.h"
#include "guiutil.h"
#include "hostshare.h"
#include "optionsmodel.h"
#include "ravenunits.h"
#include "walletmodel.h"
#include "base58.h"
#include "script/standard.h"
#include "utiltime.h"
#include "validation.h"
#include "wallet/coincontrol.h"
#include "wallet/sweep.h"
#include "wallet/wallet.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <QWidget>

#include <map>
#include <vector>

namespace {

bool looksLikeHandle(const QString& s)
{
    QString t = s.trimmed();
    if (t.startsWith(QLatin1Char('@')))
        return true;
    if (t.size() >= 26 && t.startsWith(QLatin1Char('X')))
        return false;
    if (t.size() >= 1 && t.size() <= 32) {
        for (int i = 0; i < t.size(); ++i) {
            const QChar c = t.at(i);
            if (!c.isLetterOrNumber() && c != QLatin1Char('_'))
                return false;
        }
        return true;
    }
    return false;
}

QString statusText(const WalletModel::SendCoinsReturn& ret)
{
    switch (ret.status) {
    case WalletModel::InvalidAddress:
        return QStringLiteral("That address is not a valid X Coin address.");
    case WalletModel::InvalidAmount:
        return QStringLiteral("Enter an amount of XFER.");
    case WalletModel::AmountExceedsBalance:
        return QStringLiteral("That amount is more than the available balance.");
    case WalletModel::AmountWithFeeExceedsBalance:
        return QStringLiteral("The amount plus the fee is more than the available balance.");
    case WalletModel::DuplicateAddress:
        return QStringLiteral("That address is already in this send.");
    case WalletModel::AbsurdFee:
        return QStringLiteral("The fee for this send is too high.");
    case WalletModel::TransactionCommitFailed:
        return ret.reasonCommitFailed.isEmpty()
            ? QStringLiteral("The transaction was not accepted.")
            : ret.reasonCommitFailed;
    case WalletModel::TransactionCreationFailed:
        return QStringLiteral("Could not build that transaction.");
    case WalletModel::PaymentRequestExpired:
        return QStringLiteral("The payment request expired.");
    case WalletModel::SessionRequired:
        return QStringLiteral("Sign in before sending.");
    case WalletModel::OK:
        return QString();
    }
    return QStringLiteral("Send failed.");
}

} // namespace

namespace xcoinsend {

bool ResolveHandlesEnabled()
{
    QSettings settings;
    return settings.value(QStringLiteral("xui/resolveHandles"), true).toBool();
}

void SetResolveHandlesEnabled(bool enabled)
{
    QSettings settings;
    settings.setValue(QStringLiteral("xui/resolveHandles"), enabled);
}

static bool HandleChainIsFresh(QString* errOut)
{
    LOCK(cs_main);
    if (IsInitialBlockDownload() || chainActive.Tip() == nullptr) {
        if (errOut)
            *errOut = QStringLiteral("This node is still downloading blocks. Paste an X address until it is caught up.");
        return false;
    }
    const int64_t age = GetTime() - chainActive.Tip()->GetBlockTime();
    if (age > 60 * 60) {
        if (errOut)
            *errOut = QStringLiteral("This node is more than an hour behind the chain. Paste an X address until it catches up.");
        return false;
    }
    return true;
}

QString ResolveDestination(const QString& in, QString* displayName, QString* errOut)
{
    const QString t = in.trimmed();
    if (!looksLikeHandle(t))
        return t;
    if (!ResolveHandlesEnabled()) {
        if (errOut)
            *errOut = QStringLiteral("Handle payments are turned off. Paste an X address.");
        return QString();
    }
    if (!HandleChainIsFresh(errOut))
        return QString();
    std::string asset, addr, err;
    if (!hostshare::ResolveHolder(t.toStdString(), asset, addr, err) || addr.empty()) {
        if (errOut)
            *errOut = err.empty() ? QStringLiteral("That name has not claimed a root yet.") : QString::fromStdString(err);
        return QString();
    }
    if (displayName) {
        QString h = t;
        if (h.startsWith(QLatin1Char('@')))
            h = h.mid(1);
        *displayName = QLatin1Char('@') + h;
    }
    return QString::fromStdString(addr);
}

QString DestinationPreview(const QString& destText)
{
    const QString dest = destText.trimmed();
    if (dest.isEmpty())
        return QString();
    QString displayName;
    QString err;
    const QString resolved = ResolveDestination(dest, &displayName, &err);
    if (resolved.isEmpty())
        return err.isEmpty() ? QStringLiteral("Could not resolve that name.") : err;
    if (displayName.isEmpty())
        return QStringLiteral("Sends to %1").arg(resolved);
    return QString::fromStdString(FormatHandleSendLine(displayName.toStdString(), resolved.toStdString()));
}

void SetCoinControlEnabled(OptionsModel* options, bool enabled)
{
    if (!options || options->getCoinControlFeatures() == enabled)
        return;
    options->setData(options->index(OptionsModel::CoinControlFeatures), enabled);
}

bool CoinControlEnabled(WalletModel* model)
{
    return model && model->getOptionsModel() && model->getOptionsModel()->getCoinControlFeatures();
}

QString CoinSelectionText(bool enabled)
{
    if (!enabled)
        return QStringLiteral("Coins are chosen automatically.");
    if (!CoinControlDialog::coinControl || !CoinControlDialog::coinControl->HasSelected())
        return QStringLiteral("No coins chosen yet. Selection stays automatic until you pick.");
    std::vector<COutPoint> selected;
    CoinControlDialog::coinControl->ListSelected(selected);
    return QStringLiteral("%1 coin(s) selected for this send.").arg(static_cast<int>(selected.size()));
}

static std::vector<CRecipient> QuoteRecipients(WalletModel* model, const QString& addressText, const QString& amountText)
{
    std::vector<CRecipient> out;
    if (!model || !model->getOptionsModel())
        return out;
    QString displayName;
    QString err;
    const QString resolved = ResolveDestination(addressText, &displayName, &err);
    if (resolved.isEmpty() || !model->validateAddress(resolved))
        return out;
    CAmount nAmount = 0;
    if (!RavenUnits::parse(model->getOptionsModel()->getDisplayUnit(), amountText.trimmed(), &nAmount) || nAmount <= 0)
        return out;
    CRecipient recipient = {GetScriptForDestination(DecodeDestination(resolved.toStdString())), nAmount, false};
    out.push_back(recipient);
    return out;
}

void ChooseCoins(QWidget* parent, const PlatformStyle* platformStyle, WalletModel* model,
                 const QString& address, const QString& amountText)
{
    if (!model)
        return;
    CoinControlDialog::setPayRecipients(QuoteRecipients(model, address, amountText));
    CoinControlDialog dlg(platformStyle, parent);
    dlg.setModel(model);
    dlg.exec();
    CoinControlDialog::setPayRecipients({});
}

void ClearCoinSelection()
{
    if (CoinControlDialog::coinControl)
        CoinControlDialog::coinControl->UnSelectAll();
}

Outcome SendResolved(QWidget* parent, WalletModel* model, const QString& resolvedAddress,
                     const QString& displayName, const QString& amountText, bool coinControl)
{
    Outcome out;
    out.result = Failed;
    if (!model || !model->getOptionsModel()) {
        out.message = QStringLiteral("Open a wallet before sending.");
        return out;
    }
    CAmount nAmount = 0;
    const int unit = model->getOptionsModel()->getDisplayUnit();
    if (!RavenUnits::parse(unit, amountText.trimmed(), &nAmount) || nAmount <= 0) {
        out.message = QStringLiteral("Enter an amount of XFER.");
        return out;
    }
    if (!model->validateAddress(resolvedAddress)) {
        out.message = QStringLiteral("That address is not a valid X Coin address.");
        return out;
    }

    WalletModel::UnlockContext ctx(model->requestUnlock());
    if (!ctx.isValid()) {
        out.result = Cancelled;
        out.message = QStringLiteral("Unlock cancelled.");
        return out;
    }

    SendCoinsRecipient recipient(resolvedAddress, displayName, nAmount, QString());
    QList<SendCoinsRecipient> recipients;
    recipients.push_back(recipient);
    WalletModelTransaction draft(recipients);

    CCoinControl ctrl;
    if (coinControl && CoinControlDialog::coinControl)
        ctrl = *CoinControlDialog::coinControl;

    WalletModel::SendCoinsReturn prepared = model->prepareTransaction(draft, ctrl);
    if (prepared.status != WalletModel::OK) {
        out.message = statusText(prepared);
        if (out.message.isEmpty())
            out.message = QStringLiteral("Could not build that transaction.");
        return out;
    }

    const CScript destScript = GetScriptForDestination(DecodeDestination(resolvedAddress.toStdString()));
    CAmount toThem = 0;
    CAmount change = 0;
    CWalletTx* built = draft.getTransaction();
    if (built && built->tx) {
        for (const CTxOut& txout : built->tx->vout) {
            if (txout.scriptPubKey == destScript)
                toThem += txout.nValue;
            else if (txout.nValue > 0)
                change += txout.nValue;
        }
    }
    const CAmount fee = draft.getTransactionFee();
    const QString line = QString::fromStdString(FormatHandleSendLine(displayName.toStdString(), resolvedAddress.toStdString()));
    const QString question = QStringLiteral("%1\n\nThey receive %2\nFee %3\nChange %4\n\nSend this?")
        .arg(line)
        .arg(RavenUnits::formatWithUnit(unit, toThem))
        .arg(RavenUnits::formatWithUnit(unit, fee))
        .arg(RavenUnits::formatWithUnit(unit, change));
    if (QMessageBox::question(parent, QStringLiteral("X Coin"), question,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        out.result = Cancelled;
        return out;
    }

    WalletModel::SendCoinsReturn sent = model->sendCoins(draft);
    if (sent.status != WalletModel::OK) {
        out.message = statusText(sent);
        if (out.message.isEmpty())
            out.message = QStringLiteral("Send failed.");
        return out;
    }

    ClearCoinSelection();
    QString txid;
    if (draft.getTransaction() && draft.getTransaction()->tx)
        txid = QString::fromStdString(draft.getTransaction()->GetHash().GetHex());
    out.result = Sent;
    out.message = txid;
    return out;
}

namespace {

QString PlanText(const CSweepPlan& plan, int unit)
{
    QString text;
    if (!plan.note.empty())
        text += QString::fromStdString(plan.note) + QStringLiteral("\n");
    text += QStringLiteral("%1 inputs  ·  %2\nFee %3  ·  result %4\n%5 transaction(s). Asset outputs are not spent.")
        .arg(plan.InputCount())
        .arg(RavenUnits::formatWithUnit(unit, plan.InputValue()))
        .arg(RavenUnits::formatWithUnit(unit, plan.Fee()))
        .arg(RavenUnits::formatWithUnit(unit, plan.Result()))
        .arg((int)plan.batches.size());
    for (const CSweepBatch& batch : plan.batches) {
        const QString dest = QString::fromStdString(batch.destination);
        text += QStringLiteral("\n%1 coins → %2  (fee %3)")
            .arg((int)batch.inputs.size())
            .arg(dest)
            .arg(RavenUnits::formatWithUnit(unit, batch.fee));
        if (batch.change > 0)
            text += QStringLiteral("\nchange %1 to a fresh address")
                .arg(RavenUnits::formatWithUnit(unit, batch.change));
    }
    return text;
}

void RunSweepDialog(QWidget* parent, WalletModel* model, SweepMode mode)
{
    if (!model || !model->getWallet()) {
        QMessageBox::information(parent, QStringLiteral("X Coin"), QStringLiteral("Open a wallet first."));
        return;
    }
    const int unit = model->getOptionsModel() ? model->getOptionsModel()->getDisplayUnit() : 0;
    QDialog dlg(parent);
    dlg.setWindowTitle(mode == SWEEP_SEND_ALL ? QStringLiteral("Send all from address") : QStringLiteral("Consolidate XFER"));
    dlg.setMinimumWidth(460);
    QVBoxLayout* lay = new QVBoxLayout(&dlg);

    QLabel* intro = new QLabel(mode == SWEEP_SEND_ALL
        ? QStringLiteral("Sweep every unlocked XFER output on one address, including dust. The fee comes out of the amount. Asset outputs stay where they are.")
        : QStringLiteral("Merge fragmented XFER outputs into a fresh address. Each address that is spent is spent in full. Asset outputs are not touched."));
    intro->setWordWrap(true);
    lay->addWidget(intro);

    QComboBox* fromBox = new QComboBox;
    fromBox->addItem(mode == SWEEP_CONSOLIDATE ? QStringLiteral("Every fragmented address") : QStringLiteral("Choose an address"), QString());
    {
        std::vector<COutput> coins;
        model->getWallet()->AvailableCoins(coins, true, nullptr, 0);
        std::map<QString, std::pair<int, CAmount>> sums;
        for (const COutput& coin : coins) {
            const CTxOut& txout = coin.tx->tx->vout[coin.i];
            if (!IsSweepableXfer(txout.scriptPubKey, txout.nValue))
                continue;
            CTxDestination dest;
            if (!ExtractDestination(txout.scriptPubKey, dest))
                continue;
            const QString addr = QString::fromStdString(EncodeDestination(dest));
            sums[addr].first += 1;
            sums[addr].second += txout.nValue;
        }
        for (auto it = sums.begin(); it != sums.end(); ++it) {
            fromBox->addItem(QStringLiteral("%1  ·  %2 coins  ·  %3")
                .arg(it->first)
                .arg(it->second.first)
                .arg(RavenUnits::formatWithUnit(unit, it->second.second)),
                it->first);
        }
    }
    lay->addWidget(fromBox);

    QLineEdit* toEdit = nullptr;
    if (mode == SWEEP_SEND_ALL) {
        toEdit = new QLineEdit;
        toEdit->setPlaceholderText(QStringLiteral("Destination X address"));
        lay->addWidget(toEdit);
    }

    QLabel* summary = new QLabel(QStringLiteral("Preview shows the input count, fee, and result before anything is signed."));
    summary->setWordWrap(true);
    lay->addWidget(summary);

    QHBoxLayout* buttons = new QHBoxLayout;
    QPushButton* previewBtn = new QPushButton(QStringLiteral("Preview"));
    QPushButton* sendBtn = new QPushButton(mode == SWEEP_SEND_ALL ? QStringLiteral("Send all") : QStringLiteral("Consolidate"));
    QPushButton* cancelBtn = new QPushButton(QStringLiteral("Cancel"));
    sendBtn->setEnabled(false);
    buttons->addWidget(previewBtn);
    buttons->addWidget(sendBtn);
    buttons->addStretch(1);
    buttons->addWidget(cancelBtn);
    lay->addLayout(buttons);

    CSweepPlan plan;
    plan.ok = false;

    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(fromBox, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), [&](int) {
        sendBtn->setEnabled(false);
        plan.ok = false;
    });
    if (toEdit) {
        QObject::connect(toEdit, &QLineEdit::textChanged, [&](const QString&) {
            sendBtn->setEnabled(false);
            plan.ok = false;
        });
    }
    QObject::connect(previewBtn, &QPushButton::clicked, [&]() {
        const QString from = fromBox->currentData().toString();
        if (mode == SWEEP_SEND_ALL && from.isEmpty()) {
            summary->setText(QStringLiteral("Choose the address to sweep."));
            return;
        }
        QString to;
        if (toEdit) {
            to = toEdit->text().trimmed();
            if (!model->validateAddress(to)) {
                summary->setText(QStringLiteral("Enter a valid destination address. The fee is taken from the swept amount."));
                return;
            }
        }
        {
            LOCK2(cs_main, model->getWallet()->cs_wallet);
            plan = PlanSweep(*model->getWallet(), mode, from.toStdString(), to.toStdString());
        }
        if (!plan.ok) {
            summary->setText(QString::fromStdString(plan.error.empty() ? "Could not build that transaction." : plan.error));
            sendBtn->setEnabled(false);
            return;
        }
        summary->setText(PlanText(plan, unit));
        sendBtn->setEnabled(true);
    });
    QObject::connect(sendBtn, &QPushButton::clicked, [&]() {
        if (!plan.ok)
            return;
        if (QMessageBox::question(&dlg, QStringLiteral("X Coin"),
                PlanText(plan, unit) + QStringLiteral("\n\nSign and send?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        WalletModel::UnlockContext ctx(model->requestUnlock());
        if (!ctx.isValid())
            return;
        std::vector<uint256> txids;
        std::string err;
        bool committed = false;
        {
            LOCK2(cs_main, model->getWallet()->cs_wallet);
            committed = CommitSweep(*model->getWallet(), plan, txids, err);
        }
        if (!committed) {
            QMessageBox::warning(&dlg, QStringLiteral("X Coin"),
                QString::fromStdString(err.empty() ? "Send failed." : err));
            return;
        }
        QString ids;
        for (const uint256& id : txids) {
            if (!ids.isEmpty())
                ids += QLatin1Char('\n');
            ids += QString::fromStdString(id.GetHex());
        }
        GUIUtil::ShowToast(parent, mode == SWEEP_SEND_ALL ? QStringLiteral("Sent all") : QStringLiteral("Consolidated"));
        QMessageBox::information(&dlg, QStringLiteral("X Coin"),
            QStringLiteral("Done.\n%1").arg(ids));
        dlg.accept();
    });

    dlg.exec();
}

} // namespace

void OpenSendAll(QWidget* parent, WalletModel* model)
{
    RunSweepDialog(parent, model, SWEEP_SEND_ALL);
}

void OpenConsolidate(QWidget* parent, WalletModel* model)
{
    RunSweepDialog(parent, model, SWEEP_CONSOLIDATE);
}

} // namespace xcoinsend
