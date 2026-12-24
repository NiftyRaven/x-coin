// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "addresslistdialog.h"

#include "assetwidgets.h"
#include "guiconstants.h"
#include "guiutil.h"
#include "platformstyle.h"
#include "psbtdialog.h"
#include "xtheme.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTableView>
#include <QVBoxLayout>

using namespace AssetWidgets;

WalletAddressModel::WalletAddressModel(QObject* parent) : QAbstractTableModel(parent)
{
}

void WalletAddressModel::setEntries(const QList<WalletAddressEntry>& entries)
{
    beginResetModel();
    list = entries;
    endResetModel();
}

int WalletAddressModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : list.size();
}

int WalletAddressModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : COLUMNS;
}

QString WalletAddressModel::assetsText(const QMap<QString, qint64>& assets)
{
    QStringList parts;
    for (auto it = assets.constBegin(); it != assets.constEnd(); ++it)
        parts << PsbtDialog::formatAsset(it.value()) + " " + it.key();
    return parts.join(", ");
}

QVariant WalletAddressModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= list.size())
        return QVariant();
    const WalletAddressEntry& e = list[index.row()];
    const auto coins = [this](qint64 amount) { return coinFormatter ? coinFormatter(amount) : PsbtDialog::formatAsset(amount); };
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        switch (index.column()) {
        case Type:
            if (e.fWatchOnly)
                return e.fChange ? tr("change, watch-only") : tr("watch-only");
            return e.fChange ? tr("change") : tr("receiving");
        case Address: return e.address;
        case Label: return e.label;
        case Transactions: return e.transactions;
        case Received: return coins(e.received);
        case Balance: return coins(e.balance);
        case Assets: return assetsText(e.assets);
        case Path: return e.path;
        }
    } else if (role == SortRole) {
        switch (index.column()) {
        case Transactions: return e.transactions;
        case Received: return e.received;
        case Balance: return e.balance;
        default: return data(index, Qt::DisplayRole);
        }
    } else if (role == Qt::TextAlignmentRole) {
        if (index.column() == Transactions || index.column() == Received || index.column() == Balance)
            return int(Qt::AlignRight | Qt::AlignVCenter);
    } else if (role == Qt::FontRole) {
        if (index.column() == Address)
            return GUIUtil::fixedPitchFont();
    } else if (role == Qt::ForegroundRole) {
        if (!e.isUsed() && index.column() == Transactions)
            return COLOR_UNCONFIRMED;
    } else if (role == EntryRole) {
        return index.row();
    }
    return QVariant();
}

QVariant WalletAddressModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();
    switch (section) {
    case Type: return tr("Type");
    case Address: return tr("Address");
    case Label: return tr("Label");
    case Transactions: return tr("Transactions");
    case Received: return tr("Received");
    case Balance: return tr("Balance");
    case Assets: return tr("Assets");
    case Path: return tr("Path");
    }
    return QVariant();
}

WalletAddressFilter::WalletAddressFilter(QObject* parent) : QSortFilterProxyModel(parent)
{
    setSortRole(WalletAddressModel::SortRole);
}

void WalletAddressFilter::setKind(int _kind)
{
    kind = _kind;
    invalidateFilter();
}

void WalletAddressFilter::setState(int _state)
{
    state = _state;
    invalidateFilter();
}

void WalletAddressFilter::setText(const QString& _text)
{
    text = _text;
    invalidateFilter();
}

bool WalletAddressFilter::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    const WalletAddressModel* model = qobject_cast<const WalletAddressModel*>(sourceModel());
    if (!model || row >= model->entries().size())
        return false;
    const WalletAddressEntry& e = model->entries()[row];
    if ((kind == Receiving && (e.fChange || e.fWatchOnly)) || (kind == Change && !e.fChange) || (kind == WatchOnly && !e.fWatchOnly))
        return false;
    if ((state == Used && !e.isUsed()) || (state == Unused && e.isUsed()) || (state == Funded && !e.hasBalance()))
        return false;
    if (!text.isEmpty() && !e.address.contains(text, Qt::CaseInsensitive) && !e.label.contains(text, Qt::CaseInsensitive)) {
        bool fAsset = false;
        for (const QString& name : e.assets.keys())
            fAsset = fAsset || name.contains(text, Qt::CaseInsensitive);
        if (!fAsset)
            return false;
    }
    return true;
}

AddressListDialog::AddressListDialog(const PlatformStyle* platformStyle, QWidget* parent) :
    QDialog(parent),
    addressModel(new WalletAddressModel(this)),
    proxy(new WalletAddressFilter(this))
{
    setObjectName("addressListDialog");
    setWindowTitle(tr("Wallet addresses"));
    QVBoxLayout* layout = new QVBoxLayout(this);

    QLabel* intro = text("addressListIntro", this);
    intro->setText(tr("Every address of this wallet: the ones for receiving and the ones the wallet made for change, whether they "
                      "were used, and what each holds. Using an address only once keeps your payments apart."));
    layout->addWidget(intro);

    QHBoxLayout* filters = new QHBoxLayout();
    kindBox = new QComboBox(this);
    kindBox->setObjectName("addressKind");
    kindBox->addItem(tr("All addresses"), QString::number(WalletAddressFilter::AllKinds));
    kindBox->addItem(tr("Receiving"), QString::number(WalletAddressFilter::Receiving));
    kindBox->addItem(tr("Change"), QString::number(WalletAddressFilter::Change));
    kindBox->addItem(tr("Watch-only"), QString::number(WalletAddressFilter::WatchOnly));
    QLabel* kindLabel = new QLabel(tr("&Kind:"), this);
    kindLabel->setBuddy(kindBox);
    stateBox = new QComboBox(this);
    stateBox->setObjectName("addressState");
    stateBox->addItem(tr("Used and unused"), QString::number(WalletAddressFilter::AllStates));
    stateBox->addItem(tr("Used"), QString::number(WalletAddressFilter::Used));
    stateBox->addItem(tr("Unused"), QString::number(WalletAddressFilter::Unused));
    stateBox->addItem(tr("With a balance"), QString::number(WalletAddressFilter::Funded));
    QLabel* stateLabel = new QLabel(tr("&State:"), this);
    stateLabel->setBuddy(stateBox);
    search = line("addressSearch", tr("Address, label or asset"), this, false);
    search->setAccessibleName(tr("Search"));
    search->setClearButtonEnabled(true);
    filters->addWidget(kindLabel);
    filters->addWidget(kindBox);
    filters->addWidget(stateLabel);
    filters->addWidget(stateBox);
    filters->addWidget(search, 1);
    layout->addLayout(filters);

    proxy->setSourceModel(addressModel);
    table = new QTableView(this);
    table->setObjectName("addressTable");
    table->setAccessibleName(tr("Addresses"));
    table->setModel(proxy);
    table->setSortingEnabled(true);
    table->sortByColumn(WalletAddressModel::Type, Qt::DescendingOrder);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setWordWrap(false);
    layout->addWidget(table, 1);

    totals = text("addressTotals", this);
    layout->addWidget(totals);
    result = text("addressResult", this);
    layout->addWidget(result);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttonCopy = button("buttonCopyAddress", tr("&Copy address"), tr("Copy the selected address"), this);
    buttonLabel = button("buttonEditLabel", tr("&Edit label..."), tr("Give the selected address a label"), this);
    QPushButton* buttonRefresh = button("buttonRefreshAddresses", tr("&Refresh"), tr("Read the addresses of the wallet again"), this);
    QPushButton* buttonClose = button("buttonCloseAddresses", tr("Close"), tr("Close this window"), this);
    if (platformStyle->getImagesOnButtons()) {
        buttonCopy->setIcon(platformStyle->SingleColorIcon(":/icons/editcopy"));
        buttonLabel->setIcon(platformStyle->SingleColorIcon(":/icons/edit"));
    }
    buttons->addWidget(buttonCopy);
    buttons->addWidget(buttonLabel);
    buttons->addStretch();
    buttons->addWidget(buttonRefresh);
    buttons->addWidget(buttonClose);
    layout->addLayout(buttons);

    menu = new QMenu(this);
    menu->addAction(tr("Copy address"), this, SLOT(copyAddress()));
    menu->addAction(tr("Copy label"), this, SLOT(copyLabel()));
    menu->addAction(tr("Edit label..."), this, SLOT(editLabel()));

    connect(kindBox, SIGNAL(currentIndexChanged(int)), this, SLOT(filterChanged()));
    connect(stateBox, SIGNAL(currentIndexChanged(int)), this, SLOT(filterChanged()));
    connect(search, SIGNAL(textChanged(QString)), this, SLOT(filterChanged()));
    connect(table, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(contextMenu(QPoint)));
    connect(table, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(editLabel()));
    connect(table->selectionModel(), SIGNAL(selectionChanged(QItemSelection, QItemSelection)), this, SLOT(selectionChanged()));
    connect(buttonCopy, SIGNAL(clicked()), this, SLOT(copyAddress()));
    connect(buttonLabel, SIGNAL(clicked()), this, SLOT(editLabel()));
    connect(buttonRefresh, SIGNAL(clicked()), this, SLOT(refresh()));
    connect(buttonClose, SIGNAL(clicked()), this, SLOT(reject()));

    resize(1000, 560);
    selectionChanged();
}

void AddressListDialog::setBackend(AddressListBackend* _backend)
{
    backend = _backend;
    refresh();
}

void AddressListDialog::setCoinFormatter(const std::function<QString(qint64)>& formatter)
{
    addressModel->setCoinFormatter(formatter);
}

void AddressListDialog::refresh()
{
    const QString selected = selectedAddress();
    addressModel->setEntries(backend ? backend->addresses() : QList<WalletAddressEntry>());
    table->resizeColumnsToContents();
    filterChanged();
    if (!selected.isEmpty())
        selectAddress(selected);
}

void AddressListDialog::filterChanged()
{
    proxy->setKind(kindBox->currentData().toInt());
    proxy->setState(stateBox->currentData().toInt());
    proxy->setText(search->text().trimmed());
    int receiving = 0, change = 0, used = 0, funded = 0;
    for (const WalletAddressEntry& e : addressModel->entries()) {
        receiving += !e.fChange;
        change += e.fChange;
        used += e.isUsed();
        funded += e.hasBalance();
    }
    totals->setText(tr("%1 shown. In the wallet: %2 receiving, %3 change; %4 used, %5 with a balance.")
                        .arg(proxy->rowCount()).arg(receiving).arg(change).arg(used).arg(funded));
    selectionChanged();
}

bool AddressListDialog::selectAddress(const QString& address)
{
    for (int row = 0; row < proxy->rowCount(); row++) {
        if (proxy->index(row, WalletAddressModel::Address).data().toString() == address) {
            table->selectRow(row);
            return true;
        }
    }
    return false;
}

QString AddressListDialog::selectedAddress() const
{
    const QModelIndexList rows = table->selectionModel() ? table->selectionModel()->selectedRows(WalletAddressModel::Address) : QModelIndexList();
    return rows.isEmpty() ? QString() : rows.first().data().toString();
}

void AddressListDialog::selectionChanged()
{
    const bool fSelected = !selectedAddress().isEmpty();
    buttonCopy->setEnabled(fSelected);
    buttonLabel->setEnabled(fSelected && backend);
}

void AddressListDialog::contextMenu(const QPoint& point)
{
    if (table->indexAt(point).isValid())
        menu->exec(QCursor::pos());
}

void AddressListDialog::copyAddress()
{
    const QString address = selectedAddress();
    if (!address.isEmpty())
        GUIUtil::setClipboard(address);
}

void AddressListDialog::copyLabel()
{
    const QModelIndexList rows = table->selectionModel()->selectedRows(WalletAddressModel::Label);
    if (!rows.isEmpty())
        GUIUtil::setClipboard(rows.first().data().toString());
}

void AddressListDialog::editLabel()
{
    const QString address = selectedAddress();
    if (address.isEmpty() || !backend)
        return;
    const QModelIndexList rows = table->selectionModel()->selectedRows(WalletAddressModel::Label);
    QInputDialog input(this);
    input.setObjectName("labelInput");
    input.setWindowTitle(tr("Edit label"));
    input.setLabelText(tr("Label of %1:").arg(address));
    input.setTextValue(rows.isEmpty() ? QString() : rows.first().data().toString());
    if (input.exec() != QDialog::Accepted)
        return;
    const QString label = input.textValue().trimmed();
    QString error;
    if (!backend->setLabel(address, label, error)) {
        result->setText(tr("The label wasn't changed: %1").arg(error));
        result->setStyleSheet(QStringLiteral("color: ") + XThemeCss("negative"));
        return;
    }
    result->setText(QString());
    refresh();
    Q_EMIT labelChanged(address, label);
}
