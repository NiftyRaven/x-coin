// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "psbtdialog.h"

#include "assetworker.h"
#include "assetwidgets.h"
#include "guiconstants.h"
#include "guiutil.h"
#include "platformstyle.h"
#include "xtheme.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cstdlib>

using namespace AssetWidgets;

static const char PSBT_MAGIC[] = "psbt\xff";

PsbtDialog::PsbtDialog(const PlatformStyle* platformStyle, QWidget* parent) :
    QDialog(parent),
    worker(new AssetWorker(this))
{
    setObjectName("psbtDialog");
    setWindowTitle(tr("Partially signed transaction"));
    QVBoxLayout* layout = new QVBoxLayout(this);

    QLabel* intro = text("psbtIntro", this);
    intro->setText(tr("A transaction that one or more wallets still have to sign (PSBT). Load it, check every input and output, "
                      "sign it with this wallet, then save it for the next signer or send it when it is complete. "
                      "An offline wallet signs a PSBT that an online watch-only wallet made with \"Create unsigned\" on the Send page."));
    layout->addWidget(intro);

    QHBoxLayout* loadRow = new QHBoxLayout();
    buttonLoad = button("buttonLoadPsbt", tr("&Load file..."), tr("Open a PSBT file (binary or base64)"), this);
    buttonPaste = button("buttonPastePsbt", tr("&Paste"), tr("Take a PSBT from the clipboard"), this);
    buttonCombine = button("buttonCombinePsbt", tr("Co&mbine with..."), tr("Add the signatures of another copy of the same transaction"), this);
    QMenu* combineMenu = new QMenu(buttonCombine);
    combineMenu->setObjectName("combineMenu");
    combineMenu->addAction(tr("A file..."), this, SLOT(combineFile()))->setObjectName("combineFromFile");
    combineMenu->addAction(tr("The clipboard"), this, SLOT(combineClipboard()))->setObjectName("combineFromClipboard");
    buttonCombine->setMenu(combineMenu);
    if (platformStyle->getImagesOnButtons()) {
        buttonLoad->setIcon(platformStyle->SingleColorIcon(":/icons/open"));
        buttonPaste->setIcon(platformStyle->SingleColorIcon(":/icons/editpaste"));
    }
    loadRow->addWidget(buttonLoad);
    loadRow->addWidget(buttonPaste);
    loadRow->addWidget(buttonCombine);
    loadRow->addStretch();
    layout->addLayout(loadRow);

    psbtText = new QPlainTextEdit(this);
    psbtText->setObjectName("psbtText");
    psbtText->setAccessibleName(tr("PSBT in base64"));
    psbtText->setPlaceholderText(tr("PSBT in base64 (starts with cHNidP8)"));
    psbtText->setFont(GUIUtil::fixedPitchFont());
    psbtText->setMaximumHeight(psbtText->fontMetrics().lineSpacing() * 4 + 12);
    psbtText->setTabChangesFocus(true);
    layout->addWidget(psbtText);

    status = new QLabel(this);
    status->setObjectName("psbtStatus");
    status->setWordWrap(true);
    QFont bold = status->font();
    bold.setBold(true);
    status->setFont(bold);
    layout->addWidget(status);

    auto makeTable = [this](const char* name, const QString& title, const QStringList& headers) {
        QTableWidget* table = new QTableWidget(0, headers.size(), this);
        table->setObjectName(name);
        table->setAccessibleName(title);
        table->setHorizontalHeaderLabels(headers);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setStretchLastSection(true);
        table->setWordWrap(false);
        return table;
    };
    QLabel* inputsTitle = new QLabel(tr("Inputs"), this);
    layout->addWidget(inputsTitle);
    inputs = makeTable("psbtInputs", tr("Inputs"), {tr("Coin"), tr("Address"), tr("Amount"), tr("Asset"), tr("Signed")});
    layout->addWidget(inputs, 1);
    QLabel* outputsTitle = new QLabel(tr("Outputs"), this);
    layout->addWidget(outputsTitle);
    outputs = makeTable("psbtOutputs", tr("Outputs"), {tr("#"), tr("Address"), tr("Amount"), tr("Asset"), tr("What it does")});
    layout->addWidget(outputs, 1);

    summary = text("psbtSummary", this);
    layout->addWidget(summary);
    warnings = warning("psbtWarnings", this);
    layout->addWidget(warnings);
    result = text("psbtResult", this);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    layout->addWidget(result);

    QHBoxLayout* actions = new QHBoxLayout();
    buttonSign = button("buttonSignPsbt", tr("&Sign"), tr("Sign the inputs of this wallet"), this);
    buttonFinalize = button("buttonFinalizePsbt", tr("Finali&ze"), tr("Build the final scripts of the inputs that have every signature"), this);
    buttonBroadcast = button("buttonBroadcastPsbt", tr("&Broadcast"), tr("Send the complete transaction to the network"), this);
    buttonSave = button("buttonSavePsbt", tr("Sa&ve..."), tr("Save the PSBT for the next signer"), this);
    buttonCopy = button("buttonCopyPsbt", tr("&Copy"), tr("Copy the PSBT in base64"), this);
    buttonCopyHex = button("buttonCopyHex", tr("Copy &transaction"), tr("Copy the complete transaction in hex"), this);
    QPushButton* buttonClose = button("buttonClosePsbt", tr("Close"), tr("Close this window"), this);
    if (platformStyle->getImagesOnButtons()) {
        buttonBroadcast->setIcon(platformStyle->SingleColorIcon(":/icons/send"));
        buttonCopy->setIcon(platformStyle->SingleColorIcon(":/icons/editcopy"));
    }
    actions->addWidget(buttonSign);
    actions->addWidget(buttonFinalize);
    actions->addWidget(buttonBroadcast);
    actions->addStretch();
    actions->addWidget(buttonSave);
    actions->addWidget(buttonCopy);
    actions->addWidget(buttonCopyHex);
    actions->addWidget(buttonClose);
    layout->addLayout(actions);

    connect(buttonLoad, SIGNAL(clicked()), this, SLOT(loadFile()));
    connect(buttonPaste, SIGNAL(clicked()), this, SLOT(paste()));
    connect(buttonSign, SIGNAL(clicked()), this, SLOT(sign()));
    connect(buttonFinalize, SIGNAL(clicked()), this, SLOT(finalize()));
    connect(buttonBroadcast, SIGNAL(clicked()), this, SLOT(broadcast()));
    connect(buttonSave, SIGNAL(clicked()), this, SLOT(saveFile()));
    connect(buttonCopy, SIGNAL(clicked()), this, SLOT(copy()));
    connect(buttonCopyHex, SIGNAL(clicked()), this, SLOT(copyHex()));
    connect(buttonClose, SIGNAL(clicked()), this, SLOT(reject()));
    connect(psbtText, SIGNAL(textChanged()), this, SLOT(textEdited()));

    resize(860, 680);
    showInfo();
}

PsbtDialog::~PsbtDialog()
{
}

void PsbtDialog::setBackend(PsbtBackend* _backend)
{
    backend = _backend;
    updateButtons();
}

void PsbtDialog::setCoinFormatter(const std::function<QString(qint64)>& formatter)
{
    coinFormatter = formatter;
}

void PsbtDialog::setUnlocker(const std::function<std::shared_ptr<void>()>& _unlocker)
{
    unlocker = _unlocker;
}

bool PsbtDialog::isWorking() const
{
    return worker->isWorking();
}

QString PsbtDialog::statusText() const
{
    return status->text();
}

QString PsbtDialog::psbt() const
{
    return psbtText->toPlainText().trimmed();
}

void PsbtDialog::setPsbt(const QString& psbt)
{
    fIgnoreEdit = true;
    psbtText->setPlainText(psbt.trimmed());
    fIgnoreEdit = false;
    strHex.clear();
    analyse();
}

QString PsbtDialog::fromFileData(const QByteArray& data)
{
    if (data.startsWith(QByteArray(PSBT_MAGIC, 5)))
        return QString::fromLatin1(data.toBase64());
    return QString::fromLatin1(data).simplified().remove(' ');
}

QByteArray PsbtDialog::toFileData(const QString& psbt)
{
    return QByteArray::fromBase64(psbt.trimmed().toLatin1());
}

QString PsbtDialog::formatAsset(qint64 amount)
{
    QString number = QString("%1%2.%3").arg(amount < 0 ? "-" : "").arg(std::abs(amount) / 100000000).arg(std::abs(amount) % 100000000, 8, 10, QChar('0'));
    while (number.endsWith('0'))
        number.chop(1);
    if (number.endsWith('.'))
        number.chop(1);
    return number;
}

QString PsbtDialog::formatCoins(qint64 amount) const
{
    if (coinFormatter)
        return coinFormatter(amount);
    return formatAsset(amount);
}

void PsbtDialog::textEdited()
{
    if (fIgnoreEdit)
        return;
    strHex.clear();
    analyse();
}

void PsbtDialog::analyse()
{
    const QString current = psbt();
    if (!backend || current.isEmpty()) {
        fValid = false;
        currentInfo = PsbtInfo();
        result->clear();
        showInfo();
        return;
    }
    PsbtBackend* b = backend;
    if (!worker->start([b, current, this]() -> AssetWorker::Result {
            PsbtInfo info;
            QString error;
            const bool fOk = b->analyse(current, info, error);
            return [this, current, fOk, info, error]() {
                if (current != psbt()) { // it changed meanwhile
                    analyse();
                    return;
                }
                fValid = fOk;
                currentInfo = fOk ? info : PsbtInfo();
                showInfo();
                if (!fOk)
                    showResult(tr("This is not a PSBT that can be read: %1").arg(error), true);
            };
        })) {
        // Read again when the work that runs now is done
        QMetaObject::invokeMethod(this, "textEdited", Qt::QueuedConnection);
    }
    updateButtons();
}

void PsbtDialog::showInfo()
{
    inputs->setRowCount(0);
    outputs->setRowCount(0);
    if (!fValid) {
        status->setText(psbt().isEmpty() ? tr("Load a PSBT from a file or paste it.") : tr("Not a PSBT."));
        summary->clear();
        setWarning(warnings, QString());
        updateButtons();
        return;
    }
    const PsbtInfo& info = currentInfo;
    auto cell = [](QTableWidget* table, int row, int column, const QString& value, Qt::Alignment align = Qt::AlignLeft | Qt::AlignVCenter) {
        QTableWidgetItem* item = new QTableWidgetItem(value);
        item->setTextAlignment(align);
        item->setToolTip(value);
        table->setItem(row, column, item);
    };
    const Qt::Alignment right = Qt::AlignRight | Qt::AlignVCenter;
    for (int i = 0; i < info.inputs.size(); i++) {
        const PsbtInput& in = info.inputs[i];
        inputs->insertRow(i);
        cell(inputs, i, 0, in.outpoint);
        cell(inputs, i, 1, in.address.isEmpty() ? tr("(not known)") : in.address + (in.fMine ? " " + tr("(this wallet)") : QString()));
        cell(inputs, i, 2, in.amount < 0 ? tr("(not known)") : formatCoins(in.amount), right);
        cell(inputs, i, 3, in.asset.isEmpty() ? QString() : formatAsset(in.assetAmount) + " " + in.asset);
        QString signedText;
        if (in.fFinal)
            signedText = tr("complete");
        else if (!in.missing.isEmpty())
            signedText = tr("needs %1").arg(in.missing.join(", "));
        else if (in.signatures)
            signedText = tr("%n signature(s)", "", in.signatures);
        else
            signedText = tr("not signed");
        if (!in.state.isEmpty() && in.state != "unspent" && in.state != "unconfirmed")
            signedText += " - " + in.state;
        cell(inputs, i, 4, signedText);
    }
    for (int i = 0; i < info.outputs.size(); i++) {
        const PsbtOutput& out = info.outputs[i];
        outputs->insertRow(i);
        cell(outputs, i, 0, QString::number(out.vout), right);
        QString address = out.address;
        if (out.fMine)
            address += " " + tr("(this wallet)");
        if (!out.change.isEmpty())
            address += " " + tr("(change: %1)").arg(out.change);
        if (out.fBurn)
            address += " " + tr("(burn)");
        cell(outputs, i, 1, address);
        cell(outputs, i, 2, formatCoins(out.amount), right);
        cell(outputs, i, 3, out.asset.isEmpty() ? QString() : formatAsset(out.assetAmount) + " " + out.asset);
        cell(outputs, i, 4, out.type);
    }
    inputs->resizeColumnsToContents();
    outputs->resizeColumnsToContents();

    QString state;
    if (!info.fThisChain)
        state = tr("This PSBT is for another chain. Don't sign it here.");
    else if (!strHex.isEmpty() || info.fComplete)
        state = tr("Complete: every input is signed. It can be broadcast.");
    else if (info.signable > 0)
        state = tr("This wallet can sign %n input(s).", "", info.signable);
    else if (info.next == "finalizer")
        state = tr("Every signature is there: finalize it.");
    else if (info.next == "updater" || info.next == "creator")
        state = tr("Information is missing for signing (%1).").arg(info.next);
    else
        state = tr("Waiting for other signers: save it or copy it for them.");
    status->setText(state);

    QStringList lines;
    if (!info.txid.isEmpty())
        lines << tr("Transaction ID: %1").arg(info.txid);
    QStringList fee;
    fee << (info.fee >= 0 ? tr("Fee: %1").arg(formatCoins(info.fee)) : tr("Fee: not known, an input's output is missing"));
    if (info.feeRate >= 0)
        fee << tr("%1/kB").arg(formatCoins(info.feeRate));
    if (info.size > 0)
        fee << tr("about %n byte(s) when signed", "", info.size);
    lines << fee.join(", ");
    if (info.fWalletKnown) {
        QStringList change;
        change << tr("coins %1%2").arg(info.walletCoins > 0 ? "+" : "", formatCoins(info.walletCoins));
        for (auto it = info.walletAssets.constBegin(); it != info.walletAssets.constEnd(); ++it)
            change << QString("%1 %2%3").arg(it.key(), it.value() > 0 ? "+" : "", formatAsset(it.value()));
        lines << tr("This wallet: %1").arg(change.join(", "));
    }
    summary->setText(lines.join("\n"));

    QStringList notes;
    if (!info.fSignaturesValid)
        notes << tr("A signature does not fit the transaction: %1").arg(info.signatureError);
    if (info.fRulesKnown && !info.fRulesValid)
        notes << tr("The transaction breaks a rule of the chain: %1").arg(info.rulesReason);
    notes << info.warnings;
    setWarning(warnings, notes.join("\n"));
    updateButtons();
}

void PsbtDialog::showResult(const QString& value, bool fError)
{
    result->setText(value);
    // X Coin: the theme colour for bad news, readable on every theme
    result->setStyleSheet(fError ? QStringLiteral("color: ") + XThemeCss("negative") : QString());
    result->setAccessibleDescription(value);
}

void PsbtDialog::updateButtons()
{
    const bool fIdle = !worker->isWorking() && backend;
    const bool fUsable = fIdle && fValid && currentInfo.fThisChain;
    buttonLoad->setEnabled(!worker->isWorking());
    buttonPaste->setEnabled(!worker->isWorking());
    buttonCombine->setEnabled(fUsable);
    buttonSign->setEnabled(fUsable && backend->canSign() && currentInfo.signable > 0);
    buttonFinalize->setEnabled(fUsable && !currentInfo.fComplete && currentInfo.next == "finalizer");
    buttonBroadcast->setEnabled(fUsable && (currentInfo.fComplete || !strHex.isEmpty() || currentInfo.next == "finalizer") && (!currentInfo.fRulesKnown || currentInfo.fRulesValid));
    buttonSave->setEnabled(fValid);
    buttonCopy->setEnabled(fValid);
    buttonCopyHex->setVisible(!strHex.isEmpty());
}

void PsbtDialog::loadFile()
{
    const QString name = GUIUtil::getOpenFileName(this, tr("Load a partially signed transaction"), QString(), tr("Partially signed transaction (*.psbt *.txt);;All files (*)"), nullptr);
    if (name.isEmpty())
        return;
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) {
        showResult(tr("The file can't be read."), true);
        return;
    }
    result->clear();
    setPsbt(fromFileData(file.readAll()));
}

void PsbtDialog::paste()
{
    result->clear();
    setPsbt(fromFileData(QApplication::clipboard()->text().toLatin1()));
}

void PsbtDialog::combineFile()
{
    const QString name = GUIUtil::getOpenFileName(this, tr("Combine with a partially signed transaction"), QString(), tr("Partially signed transaction (*.psbt *.txt);;All files (*)"), nullptr);
    if (name.isEmpty())
        return;
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) {
        showResult(tr("The file can't be read."), true);
        return;
    }
    combineWith(fromFileData(file.readAll()));
}

void PsbtDialog::combineClipboard()
{
    combineWith(fromFileData(QApplication::clipboard()->text().toLatin1()));
}

void PsbtDialog::combineWith(const QString& other)
{
    if (!backend || !fValid || other.isEmpty())
        return;
    PsbtBackend* b = backend;
    const QStringList both = {psbt(), other};
    worker->start([b, both, this]() -> AssetWorker::Result {
        QString combined, error;
        const bool fOk = b->combine(both, combined, error);
        return [this, fOk, combined, error]() {
            if (!fOk) {
                showResult(tr("These can't be combined: %1").arg(error), true);
                updateButtons();
                return;
            }
            showResult(tr("Combined with the other copy."), false);
            setPsbt(combined);
        };
    });
    updateButtons();
}

void PsbtDialog::sign()
{
    if (!backend || !fValid)
        return;
    std::shared_ptr<void> unlocked;
    if (unlocker) {
        unlocked = unlocker();
        if (!unlocked)
            return;
    }
    PsbtBackend* b = backend;
    const QString current = psbt();
    worker->start([b, current, unlocked, this]() -> AssetWorker::Result {
        QString signedPsbt, error;
        bool fSigned = false;
        const bool fOk = b->sign(current, signedPsbt, fSigned, error);
        return [this, fOk, fSigned, signedPsbt, error]() {
            if (!fOk) {
                showResult(tr("Signing failed: %1").arg(error), true);
                updateButtons();
                return;
            }
            showResult(fSigned ? tr("Signed with this wallet.") : tr("This wallet has nothing to sign here."), !fSigned);
            setPsbt(signedPsbt);
        };
    });
    updateButtons();
}



void PsbtDialog::finalize()
{
    if (!backend || !fValid)
        return;
    PsbtBackend* b = backend;
    const QString current = psbt();
    worker->start([b, current, this]() -> AssetWorker::Result {
        QString finalized, hex, error;
        const bool fOk = b->finalize(current, finalized, hex, error);
        return [this, fOk, finalized, hex, error]() {
            if (!fOk) {
                showResult(tr("Finalizing failed: %1").arg(error), true);
                updateButtons();
                return;
            }
            setPsbt(finalized);
            strHex = hex;
            showResult(hex.isEmpty() ? tr("Finalized the inputs that were complete. Others still have to sign.") : tr("Complete. Broadcast it, or copy the transaction to send it elsewhere."), false);
            showInfo();
        };
    });
    updateButtons();
}

void PsbtDialog::broadcast()
{
    if (!backend || !fValid)
        return;
    QList<QPair<QString, QString> > rows;
    for (const PsbtOutput& out : currentInfo.outputs) {
        if (!out.change.isEmpty() || out.address.isEmpty())
            continue;
        QString what = formatCoins(out.amount);
        if (!out.asset.isEmpty())
            what = formatAsset(out.assetAmount) + " " + out.asset + (out.amount ? ", " + what : QString());
        rows << qMakePair(out.address, what);
    }
    if (currentInfo.fee >= 0)
        rows << qMakePair(tr("Fee"), formatCoins(currentInfo.fee));
    QMessageBox box(QMessageBox::Question, tr("Broadcast the transaction"), question(tr("Send this transaction to the network?"), rows, {tr("This can't be undone.")}), QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setObjectName("psbtBroadcastQuestion");
    box.setTextFormat(Qt::RichText);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
        return;

    PsbtBackend* b = backend;
    const QString current = psbt();
    const QString known = strHex;
    worker->start([b, current, known, this]() -> AssetWorker::Result {
        QString hex = known, finalized, error, txid;
        bool fOk = true;
        if (hex.isEmpty()) {
            fOk = b->finalize(current, finalized, hex, error);
            if (fOk && hex.isEmpty()) {
                fOk = false;
                error = tr("Not every input is signed yet.");
            }
        }
        fOk = fOk && b->broadcast(hex, txid, error);
        return [this, fOk, hex, txid, error]() {
            if (!fOk) {
                showResult(tr("Broadcasting failed: %1").arg(error), true);
                updateButtons();
                return;
            }
            strHex = hex;
            showResult(tr("Sent. Transaction ID: %1").arg(txid), false);
            updateButtons();
            Q_EMIT sent(txid);
        };
    });
    updateButtons();
}

void PsbtDialog::saveFile()
{
    if (!fValid)
        return;
    QString suffix;
    const QString name = GUIUtil::getSaveFileName(this, tr("Save the partially signed transaction"), currentInfo.txid.left(12) + ".psbt", tr("Partially signed transaction (*.psbt)"), &suffix);
    if (name.isEmpty())
        return;
    QFile file(name);
    if (!file.open(QIODevice::WriteOnly) || file.write(toFileData(psbt())) < 0) {
        showResult(tr("The file can't be written."), true);
        return;
    }
    showResult(tr("Saved to %1").arg(name), false);
}

void PsbtDialog::copy()
{
    GUIUtil::setClipboard(psbt());
    showResult(tr("The PSBT is on the clipboard."), false);
}

void PsbtDialog::copyHex()
{
    GUIUtil::setClipboard(strHex);
    showResult(tr("The transaction is on the clipboard."), false);
}
