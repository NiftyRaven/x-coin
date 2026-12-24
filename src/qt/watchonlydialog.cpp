// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "watchonlydialog.h"

#include "addresslistdialog.h"
#include "assetworker.h"
#include "assetwidgets.h"
#include "guiconstants.h"
#include "guiutil.h"
#include "platformstyle.h"
#include "psbtdialog.h"
#include "xtheme.h"

#include "base58.h"
#include "rpc/server.h"
#include "utilstrencodings.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

#include <univalue.h>

using namespace AssetWidgets;

CoreWatchOnlyBackend::CoreWatchOnlyBackend(AddressListBackend* addresses, const CoreCaller& caller) : list(addresses), call(caller)
{
}

QList<WalletAddressEntry> CoreWatchOnlyBackend::addresses()
{
    QList<WalletAddressEntry> result;
    for (const WalletAddressEntry& entry : list->addresses())
        if (entry.fWatchOnly)
            result << entry;
    return result;
}

bool CoreWatchOnlyBackend::setLabel(const QString& address, const QString& label, QString& error)
{
    return list->setLabel(address, label, error);
}

bool CoreWatchOnlyBackend::isAddress(const QString& text) const
{
    return IsValidDestination(DecodeDestination(text.trimmed().toStdString()));
}

UniValue CoreWatchOnlyBackend::importCall(const QString& what, const QString& label, bool fRescan, bool fAddress, std::string& method)
{
    const std::string text = what.trimmed().toStdString();
    UniValue params(UniValue::VARR);
    params.push_back(text);
    params.push_back(label.trimmed().toStdString());
    params.push_back(UniValue(fRescan));
    const bool fPubKey = !fAddress && IsHex(text) && ((text.size() == 66 && (text.substr(0, 2) == "02" || text.substr(0, 2) == "03")) || (text.size() == 130 && text.substr(0, 2) == "04"));
    if (fPubKey) {
        method = "importpubkey";
    } else {
        method = "importaddress";
        params.push_back(UniValue(!fAddress));   // a script: its P2SH address too
    }
    return params;
}

bool CoreWatchOnlyBackend::importWatch(const QString& what, const QString& label, bool fRescan, QString& error)
{
    const bool fAddress = isAddress(what);
    if (!fAddress && !IsHex(what.trimmed().toStdString())) {
        error = QObject::tr("Not an address, a public key or a script of this chain");
        return false;
    }
    std::string method;
    const UniValue params = importCall(what, label, fRescan, fAddress, method);
    UniValue reply;
    return call(method, params, reply, error);
}

bool CoreWatchOnlyBackend::canRemove() const
{
    return tableRPC["removewatchonly"] != nullptr;
}

bool CoreWatchOnlyBackend::removeWatch(const QString& address, QString& error)
{
    UniValue params(UniValue::VARR);
    params.push_back(address.toStdString());
    UniValue reply;
    return call("removewatchonly", params, reply, error);
}

WatchOnlyDialog::WatchOnlyDialog(const PlatformStyle* platformStyle, QWidget* parent) :
    QDialog(parent),
    worker(new AssetWorker(this)),
    model(new WalletAddressModel(this)),
    proxy(new WalletAddressFilter(this))
{
    setObjectName("watchOnlyDialog");
    setWindowTitle(tr("Watch-only addresses"));
    QVBoxLayout* layout = new QVBoxLayout(this);
    QLabel* intro = text("watchIntro", this);
    intro->setText(tr("Follow an address without its keys: its coins and assets show in this wallet as watch-only, and Send can make "
                      "an unsigned transaction from them for the wallet or device that has the keys."));
    layout->addWidget(intro);

    QGroupBox* box = new QGroupBox(tr("Watch a new address"), this);
    QFormLayout* form = new QFormLayout(box);
    input = line("watchInput", tr("Address, public key or script in hex"), box);
    label = line("watchLabel", tr("Optional"), box, false);
    rescan = new QCheckBox(tr("&Look for its past payments (rescans the chain, can take long)"), box);
    rescan->setObjectName("watchRescan");
    rescan->setChecked(true);
    addRow(form, tr("&Address or key:"), input);
    addRow(form, tr("La&bel:"), label);
    form->addRow(QString(), rescan);
    buttonImport = button("buttonImportWatch", tr("Wa&tch"), tr("Add it to this wallet as watch-only"), box);
    form->addRow(QString(), buttonImport);
    layout->addWidget(box);

    proxy->setSourceModel(model);
    proxy->setKind(WalletAddressFilter::WatchOnly);
    table = new QTableView(this);
    table->setObjectName("watchTable");
    table->setAccessibleName(tr("Watch-only addresses"));
    table->setModel(proxy);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSortingEnabled(true);
    for (int column : {WalletAddressModel::Type, WalletAddressModel::Received, WalletAddressModel::Path})
        table->hideColumn(column);
    layout->addWidget(table, 1);
    totals = text("watchTotals", this);
    layout->addWidget(totals);
    result = text("watchResult", this);
    layout->addWidget(result);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttonRemove = button("buttonRemoveWatch", tr("&Remove"), tr("Stop watching the selected address"), this);
    QPushButton* close = button("buttonCloseWatch", tr("Close"), tr("Close this window"), this);
    if (platformStyle->getImagesOnButtons())
        buttonRemove->setIcon(platformStyle->SingleColorIcon(":/icons/remove"));
    buttons->addWidget(buttonRemove);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);

    connect(input, SIGNAL(textChanged(QString)), this, SLOT(inputChanged()));
    connect(buttonImport, SIGNAL(clicked()), this, SLOT(importClicked()));
    connect(buttonRemove, SIGNAL(clicked()), this, SLOT(removeClicked()));
    connect(close, SIGNAL(clicked()), this, SLOT(reject()));
    connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, &WatchOnlyDialog::inputChanged);
    resize(860, 560);
    inputChanged();
}

void WatchOnlyDialog::setBackend(WatchOnlyBackend* _backend)
{
    backend = _backend;
    buttonRemove->setVisible(backend && backend->canRemove());
    refresh();
}

void WatchOnlyDialog::setCoinFormatter(const std::function<QString(qint64)>& formatter)
{
    coinFormatter = formatter;
    model->setCoinFormatter(formatter);
}

bool WatchOnlyDialog::isWorking() const
{
    return worker->isWorking();
}

QString WatchOnlyDialog::selectedAddress() const
{
    const QModelIndexList rows = table->selectionModel()->selectedRows(WalletAddressModel::Address);
    return rows.isEmpty() ? QString() : rows.first().data().toString();
}

void WatchOnlyDialog::refresh()
{
    if (!backend)
        return;
    model->setEntries(backend->addresses());
    table->resizeColumnsToContents();
    qint64 coins = 0;
    QMap<QString, qint64> assets;
    for (const WalletAddressEntry& e : model->entries()) {
        coins += e.balance;
        for (auto it = e.assets.constBegin(); it != e.assets.constEnd(); ++it)
            assets[it.key()] += it.value();
    }
    const QString coinText = coinFormatter ? coinFormatter(coins) : PsbtDialog::formatAsset(coins);
    totals->setText(model->entries().isEmpty() ? tr("No address is watched.") :
                    assets.isEmpty() ? tr("Watched: %1").arg(coinText) : tr("Watched: %1; assets: %2").arg(coinText, WalletAddressModel::assetsText(assets)));
    inputChanged();
}

void WatchOnlyDialog::inputChanged()
{
    const bool fIdle = backend && !worker->isWorking();
    buttonImport->setEnabled(fIdle && !input->text().trimmed().isEmpty());
    buttonRemove->setEnabled(fIdle && !selectedAddress().isEmpty());
}

void WatchOnlyDialog::importClicked()
{
    if (!backend || worker->isWorking())
        return;
    const QString what = input->text().trimmed();
    const QString name = label->text().trimmed();
    const bool fRescan = rescan->isChecked();
    WatchOnlyBackend* b = backend;
    result->setStyleSheet(QString());
    result->setText(fRescan ? tr("Importing and looking for past payments...") : tr("Importing..."));
    worker->start([b, what, name, fRescan, this]() -> AssetWorker::Result {
        QString error;
        const bool fOk = b->importWatch(what, name, fRescan, error);
        return [this, fOk, error, fRescan]() {
            if (!fOk) {
                result->setText(tr("Not imported: %1").arg(error));
                result->setStyleSheet(QStringLiteral("color: ") + XThemeCss("negative"));
            } else {
                result->setText(fRescan ? tr("Watching it now; past payments are counted.") : tr("Watching it now. Payments before now are only counted after a rescan."));
                input->clear();
                label->clear();
            }
            refresh();
        };
    });
    inputChanged();
}

void WatchOnlyDialog::removeClicked()
{
    const QString address = selectedAddress();
    if (!backend || !backend->canRemove() || address.isEmpty())
        return;
    QMessageBox box(QMessageBox::Question, tr("Stop watching"), tr("Stop watching %1?").arg(address), QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setObjectName("watchRemoveQuestion");
    box.setInformativeText(tr("Its transactions stay in the list until the wallet is rescanned; its coins no longer count."));
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
        return;
    QString error;
    if (!backend->removeWatch(address, error)) {
        result->setText(tr("Not removed: %1").arg(error));
        result->setStyleSheet(QStringLiteral("color: ") + XThemeCss("negative"));
        return;
    }
    result->setStyleSheet(QString());
    result->setText(tr("No longer watched."));
    refresh();
}
