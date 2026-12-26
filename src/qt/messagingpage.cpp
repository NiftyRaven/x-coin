// Copyright (c) 2026 The Raven Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "messagingpage.h"

#include "guiutil.h"
#include "platformstyle.h"
#include "sendcoinsdialog.h"
#include "ui_interface.h"
#include "xtheme.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

static const int EXPIRY_CHECK = 30 * 1000; // milliseconds
static const int SECONDS_PER_DAY = 24 * 60 * 60;

enum Tab {
    TAB_INBOX,
    TAB_CHANNELS,
    TAB_SEND
};

namespace {

QPushButton* CreateButton(const QString& name, const QString& text, const QString& tip, QWidget* parent)
{
    QPushButton* button = new QPushButton(text, parent);
    button->setObjectName(name);
    button->setToolTip(tip);
    button->setAccessibleDescription(tip);
    button->setAutoDefault(false);
    return button;
}

QLabel* CreateDetail(const QString& name, const QString& title, QFormLayout* layout, QWidget* parent)
{
    QLabel* label = new QLabel(parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    label->setFont(GUIUtil::fixedPitchFont());
    label->setWordWrap(true);
    label->setAccessibleName(title);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addRow(title, label);
    return label;
}

} // namespace

MessagingPage::MessagingPage(const PlatformStyle* _platformStyle, QWidget* parent) :
    AssetPage(_platformStyle, tr("Messaging"), tr("Channels belong to identity roots (the asset of an X account, ALICE for @alice) and their subs. The holder of an owner token (ALICE!, ALICE/NEWS!) or of a message channel (ALICE~NEWS) can send messages to everyone who has subscribed to it. A message is the hash of a file or of a transaction. It is public, and stays on the chain."), parent),
    urlOpener([](const QUrl& url) { QDesktopServices::openUrl(url); }),
    confirmDelay(SEND_CONFIRM_DELAY),
    backend(nullptr),
    fScanningMessages(false)
{
    messageModel = new MessageTableModel(this);
    messageProxy = new MessageFilterProxy(this);
    messageProxy->setSourceModel(messageModel);
    channelModel = new ChannelTableModel(this);
    channelProxy = new ChannelFilterProxy(this);
    channelProxy->setSourceModel(channelModel);

    addTab(createInbox(), tr("&Inbox"));
    addTab(createChannels(), tr("Cha&nnels"));
    addTab(createSend(), tr("Sen&d"), true);
    tabs()->setObjectName("messagingTabs");

    expiryTimer = new QTimer(this);
    connect(expiryTimer, SIGNAL(timeout()), messageModel, SLOT(updateExpired()));
    expiryTimer->start(EXPIRY_CHECK);

    connect(messageModel, &MessageTableModel::unreadCountChanged, [this](int count) {
        tabs()->setTabText(TAB_INBOX, count ? tr("&Inbox (%1)").arg(count) : tr("&Inbox"));
        channelModel->setUnread(messageModel->unreadByChannel());
        buttonMarkAll->setEnabled(count > 0);
        Q_EMIT unreadCountChanged(count);
    });

    loadNotifications();
    updateMessageButtons();
    updateChannelButtons();
    updateEmptyTexts();
    updateSendForm();
}

QWidget* MessagingPage::createInbox()
{
    QWidget* page = new QWidget(this);

    messageFilter = new QComboBox(page);
    messageFilter->setObjectName("messageFilter");
    messageFilter->addItem(tr("All messages"), MessageFilterProxy::Inbox);
    messageFilter->addItem(tr("Unread"), MessageFilterProxy::Unread);
    messageFilter->addItem(tr("Read"), MessageFilterProxy::Read);
    messageFilter->addItem(tr("Expired"), MessageFilterProxy::Expired);
    messageFilter->addItem(tr("Orphaned"), MessageFilterProxy::Orphaned);
    messageFilter->addItem(tr("Hidden"), MessageFilterProxy::Hidden);
    messageFilter->setAccessibleName(tr("Show messages with this status"));

    messageChannel = new QComboBox(page);
    messageChannel->setObjectName("messageChannel");
    messageChannel->addItem(tr("All channels"), QString());
    messageChannel->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    messageChannel->setAccessibleName(tr("Show messages of this channel"));

    messageText = new QLineEdit(page);
    messageText->setObjectName("messageText");
    messageText->setPlaceholderText(tr("Search channel, hash or transaction ID"));
    messageText->setAccessibleName(messageText->placeholderText());
    messageText->setClearButtonEnabled(true);

    buttonMarkAll = CreateButton("buttonMarkAll", tr("Mark &all as read"), tr("Mark all unread messages as read"), page);
    buttonMarkAll->setEnabled(false);

    QHBoxLayout* filterLayout = new QHBoxLayout();
    filterLayout->addWidget(messageFilter);
    filterLayout->addWidget(messageChannel);
    filterLayout->addWidget(messageText, 1);
    filterLayout->addWidget(buttonMarkAll);

    messageView = new AssetTableView(page);
    messageView->setObjectName("messageView");
    messageView->setAccessibleName(tr("Messages"));
    messageView->setSelectionMode(QAbstractItemView::SingleSelection);
    messageView->setModel(messageProxy);
    messageView->sortByColumn(MessageTableModel::Received, Qt::DescendingOrder);
    messageView->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    const int nChar = messageView->fontMetrics().averageCharWidth();
    messageView->setColumnWidth(MessageTableModel::Channel, nChar * 20);
    messageView->setColumnWidth(MessageTableModel::Received, nChar * 23);
    messageView->setColumnWidth(MessageTableModel::Expires, nChar * 23);
    messageView->setColumnWidth(MessageTableModel::Status, nChar * 10);

    QGroupBox* details = new QGroupBox(tr("Selected message"), page);
    QFormLayout* form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    detailChannel = CreateDetail("detailChannel", tr("Channel:"), form, details);
    detailTime = CreateDetail("detailTime", tr("Time:"), form, details);
    detailHash = CreateDetail("detailHash", tr("Message:"), form, details);
    detailTxid = CreateDetail("detailTxid", tr("Transaction:"), form, details);

    buttonCopyHash = CreateButton("buttonCopyHash", tr("&Copy message hash"), tr("Copy the IPFS hash or transaction ID that was sent"), details);
    buttonCopyTxid = CreateButton("buttonCopyTxid", tr("Copy &transaction ID"), tr("Copy the ID of the transaction that contains the message"), details);
    buttonRead = CreateButton("buttonRead", tr("Mark as &unread"), tr("Mark the message as read or unread"), details);
    buttonHide = CreateButton("buttonHide", tr("Hide"), tr("Move the message to the hidden messages, or back"), details);
    buttonOpen = CreateButton("buttonOpen", tr("&Open with gateway..."), tr("Open the file at the IPFS gateway in your browser. You are asked first."), details);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->addWidget(buttonCopyHash);
    buttons->addWidget(buttonCopyTxid);
    buttons->addWidget(buttonRead);
    buttons->addWidget(buttonHide);
    buttons->addStretch(1);
    buttons->addWidget(buttonOpen);

    QVBoxLayout* detailLayout = new QVBoxLayout(details);
    detailLayout->addLayout(form);
    detailLayout->addLayout(buttons);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addLayout(filterLayout);
    layout->addWidget(messageView, 1);
    layout->addWidget(details);

    connect(messageFilter, SIGNAL(currentIndexChanged(int)), this, SLOT(filterMessages()));
    connect(messageChannel, SIGNAL(currentIndexChanged(int)), this, SLOT(filterMessages()));
    connect(messageText, SIGNAL(textChanged(QString)), this, SLOT(filterMessages()));
    connect(buttonMarkAll, SIGNAL(clicked()), this, SLOT(markAllRead()));
    connect(messageView, SIGNAL(userSelected(QModelIndex)), this, SLOT(messageSelected(QModelIndex)));
    connect(messageView, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(showMessageMenu(QPoint)));
    connect(messageView->selectionModel(), SIGNAL(selectionChanged(QItemSelection,QItemSelection)), this, SLOT(updateMessageButtons()));
    connect(messageProxy, SIGNAL(dataChanged(QModelIndex,QModelIndex,QVector<int>)), this, SLOT(updateMessageButtons()));
    connect(messageProxy, SIGNAL(rowsRemoved(QModelIndex,int,int)), this, SLOT(updateMessageButtons()));
    connect(buttonCopyHash, SIGNAL(clicked()), this, SLOT(copyHash()));
    connect(buttonCopyTxid, SIGNAL(clicked()), this, SLOT(copyTxid()));
    connect(buttonRead, SIGNAL(clicked()), this, SLOT(toggleRead()));
    connect(buttonHide, SIGNAL(clicked()), this, SLOT(toggleHidden()));
    connect(buttonOpen, SIGNAL(clicked()), this, SLOT(openWithGateway()));

    // Keys for the table
    QAction* copy = new QAction(messageView);
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    connect(copy, SIGNAL(triggered()), this, SLOT(copyHash()));
    messageView->addAction(copy);
    QAction* hide = new QAction(messageView);
    hide->setShortcut(QKeySequence::Delete);
    hide->setShortcutContext(Qt::WidgetShortcut);
    connect(hide, SIGNAL(triggered()), this, SLOT(toggleHidden()));
    messageView->addAction(hide);

    return page;
}

QWidget* MessagingPage::createChannels()
{
    QWidget* page = new QWidget(this);

    channelFilter = new QComboBox(page);
    channelFilter->setObjectName("channelFilter");
    channelFilter->addItem(tr("All channels"), ChannelFilterProxy::All);
    channelFilter->addItem(tr("Subscribed"), ChannelFilterProxy::Subscribed);
    channelFilter->addItem(tr("You can send"), ChannelFilterProxy::Owned);
    channelFilter->addItem(tr("Available"), ChannelFilterProxy::Available);
    channelFilter->setAccessibleName(tr("Show these channels"));

    channelText = new QLineEdit(page);
    channelText->setObjectName("channelText");
    channelText->setPlaceholderText(tr("Name of a channel or an asset"));
    channelText->setAccessibleName(channelText->placeholderText());
    channelText->setClearButtonEnabled(true);
    channelText->setMaxLength(40);

    buttonSearch = CreateButton("buttonSearch", tr("Search the chain"), tr("Look for channels on the chain whose names start with this text"), page);

    QHBoxLayout* filterLayout = new QHBoxLayout();
    filterLayout->addWidget(channelFilter);
    filterLayout->addWidget(channelText, 1);
    filterLayout->addWidget(buttonSearch);

    channelView = new AssetTableView(page);
    channelView->setObjectName("channelView");
    channelView->setAccessibleName(tr("Channels"));
    channelView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    channelView->setModel(channelProxy);
    channelView->sortByColumn(ChannelTableModel::Name, Qt::AscendingOrder);
    const int nChar = channelView->fontMetrics().averageCharWidth();
    channelView->setColumnWidth(ChannelTableModel::Name, nChar * 28);
    channelView->setColumnWidth(ChannelTableModel::Kind, nChar * 18);
    channelView->setColumnWidth(ChannelTableModel::Subscribed, nChar * 14);
    channelView->setColumnWidth(ChannelTableModel::Owned, nChar * 15);
    channelView->setColumnWidth(ChannelTableModel::Unread, nChar * 9);

    buttonSubscribe = CreateButton("buttonSubscribe", tr("Su&bscribe"), tr("Subscribe to the selected channels, or to the name in the search field"), page);
    buttonUnsubscribe = CreateButton("buttonUnsubscribe", tr("&Unsubscribe"), tr("Stop storing the messages of the selected channels. Messages that are stored stay."), page);
    buttonScanChannels = CreateButton("buttonScanChannels", tr("Find &channels of this wallet"), tr("Read the blocks for assets that were sent to this wallet, and subscribe to their channels"), page);
    buttonScanMessages = CreateButton("buttonScanMessages", tr("Find o&ld messages"), tr("Read the blocks for messages that were sent before you subscribed, of the selected channels or of all subscribed ones"), page);

    scanHeight = new QSpinBox(page);
    scanHeight->setObjectName("scanHeight");
    scanHeight->setRange(0, 99999999);
    scanHeight->setAccessibleName(tr("Block to start with"));
    scanHeight->setToolTip(tr("The height of the block to start with, 0 for all blocks"));
    QLabel* labelHeight = new QLabel(tr("from bloc&k"), page);
    labelHeight->setBuddy(scanHeight);

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->addWidget(buttonSubscribe);
    buttons->addWidget(buttonUnsubscribe);
    buttons->addStretch(1);
    buttons->addWidget(buttonScanChannels);
    QHBoxLayout* scanLayout = new QHBoxLayout();
    scanLayout->addStretch(1);
    scanLayout->addWidget(buttonScanMessages);
    scanLayout->addWidget(labelHeight);
    scanLayout->addWidget(scanHeight);

    workText = new QLabel(page);
    workText->setObjectName("workText");
    workText->setTextFormat(Qt::PlainText);
    workText->setWordWrap(true);
    workProgress = new QProgressBar(page);
    workProgress->setObjectName("workProgress");
    workProgress->setRange(0, 100);
    workProgress->setAccessibleName(tr("Progress"));
    workProgress->hide();
    buttonCancel = CreateButton("buttonCancel", tr("Cancel"), tr("Stop the scan. What was found stays."), page);
    buttonCancel->hide();

    QHBoxLayout* workLayout = new QHBoxLayout();
    workLayout->addWidget(workText, 1);
    workLayout->addWidget(workProgress);
    workLayout->addWidget(buttonCancel);

    notifyMode = new QComboBox(page);
    notifyMode->setObjectName("notifyMode");
    notifyMode->addItem(tr("Every subscribed channel"), ChannelTableModel::NotifyAll);
    notifyMode->addItem(tr("Channels ticked in the list"), ChannelTableModel::NotifyChosen);
    notifyMode->addItem(tr("Never"), ChannelTableModel::NotifyNone);
    notifyMode->setAccessibleName(tr("Notify about new messages of"));
    notifyMode->setToolTip(tr("Show a notification when a message arrives. Never while the node is synchronizing."));
    QLabel* labelNotify = new QLabel(tr("N&otify about new messages:"), page);
    labelNotify->setBuddy(notifyMode);
    notifyNames = new QCheckBox(tr("Show the name of the channel"), page);
    notifyNames->setObjectName("notifyNames");
    notifyNames->setToolTip(tr("Without this, the notification only says that there is a message"));

    QHBoxLayout* notifyLayout = new QHBoxLayout();
    notifyLayout->addWidget(labelNotify);
    notifyLayout->addWidget(notifyMode);
    notifyLayout->addWidget(notifyNames);
    notifyLayout->addStretch(1);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addLayout(filterLayout);
    layout->addWidget(channelView, 1);
    layout->addLayout(buttons);
    layout->addLayout(scanLayout);
    layout->addLayout(workLayout);
    layout->addLayout(notifyLayout);

    connect(channelFilter, SIGNAL(currentIndexChanged(int)), this, SLOT(filterChannels()));
    connect(channelText, SIGNAL(textChanged(QString)), this, SLOT(filterChannels()));
    connect(channelText, SIGNAL(returnPressed()), this, SLOT(searchClicked()));
    connect(buttonSearch, SIGNAL(clicked()), this, SLOT(searchClicked()));
    connect(channelView, SIGNAL(customContextMenuRequested(QPoint)), this, SLOT(showChannelMenu(QPoint)));
    connect(channelView->selectionModel(), SIGNAL(selectionChanged(QItemSelection,QItemSelection)), this, SLOT(updateChannelButtons()));
    connect(channelProxy, SIGNAL(dataChanged(QModelIndex,QModelIndex,QVector<int>)), this, SLOT(updateChannelButtons()));
    connect(channelProxy, SIGNAL(rowsRemoved(QModelIndex,int,int)), this, SLOT(updateChannelButtons()));
    connect(buttonSubscribe, SIGNAL(clicked()), this, SLOT(subscribeClicked()));
    connect(buttonUnsubscribe, SIGNAL(clicked()), this, SLOT(unsubscribeClicked()));
    connect(buttonScanChannels, SIGNAL(clicked()), this, SLOT(scanChannelsClicked()));
    connect(buttonScanMessages, SIGNAL(clicked()), this, SLOT(scanMessagesClicked()));
    connect(buttonCancel, &QPushButton::clicked, [this]() { if (backend) backend->cancelWork(); });
    connect(notifyMode, SIGNAL(currentIndexChanged(int)), this, SLOT(saveNotifications()));
    connect(notifyNames, SIGNAL(toggled(bool)), this, SLOT(saveNotifications()));
    connect(channelModel, SIGNAL(notifyChanged()), this, SLOT(saveNotifications()));

    return page;
}

QWidget* MessagingPage::createSend()
{
    QWidget* page = new QWidget(this);

    sendChannel = new QComboBox(page);
    sendChannel->setObjectName("sendChannel");
    sendChannel->setFont(GUIUtil::fixedPitchFont());
    sendChannel->setToolTip(tr("The channels whose token is in this wallet"));
    QLabel* labelChannel = new QLabel(tr("Channe&l:"), page);
    labelChannel->setBuddy(sendChannel);

    sendHash = new QLineEdit(page);
    sendHash->setObjectName("sendHash");
    sendHash->setFont(GUIUtil::fixedPitchFont());
    sendHash->setPlaceholderText(tr("IPFS hash (Qm...) or transaction ID"));
    sendHash->setMaxLength(128);
    sendHash->setToolTip(tr("The file has to be added to IPFS with another program; the wallet only sends its hash"));
    QLabel* labelHash = new QLabel(tr("M&essage:"), page);
    labelHash->setBuddy(sendHash);
    sendHashText = new QLabel(page);
    sendHashText->setObjectName("sendHashText");
    sendHashText->setWordWrap(true);

    sendExpires = new QCheckBox(tr("The message e&xpires"), page);
    sendExpires->setObjectName("sendExpires");
    sendExpires->setToolTip(tr("Tells the readers when the message is outdated. It stays on the chain."));
    sendExpiry = new QDateTimeEdit(page);
    sendExpiry->setObjectName("sendExpiry");
    sendExpiry->setCalendarPopup(true);
    sendExpiry->setDisplayFormat("yyyy-MM-dd hh:mm");
    sendExpiry->setAccessibleName(tr("Time of expiry"));
    sendExpiry->setDateTime(QDateTime::currentDateTime().addDays(7));
    sendExpiry->setEnabled(false);
    sendExpiryText = new QLabel(page);
    sendExpiryText->setObjectName("sendExpiryText");
    sendExpiryText->setWordWrap(true);

    QHBoxLayout* expiryLayout = new QHBoxLayout();
    expiryLayout->addWidget(sendExpires);
    expiryLayout->addWidget(sendExpiry);
    expiryLayout->addStretch(1);

    buttonSend = CreateButton("buttonSend", tr("&Review and send..."), tr("Show the fee and ask before anything is sent"), page);
    buttonSend->setDefault(true);
    sendText = new QLabel(page);
    sendText->setObjectName("sendText");
    sendText->setWordWrap(true);
    sendText->setTextFormat(Qt::PlainText);
    sendText->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);

    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addWidget(buttonSend);
    buttonLayout->addStretch(1);

    QFormLayout* form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(labelChannel, sendChannel);
    form->addRow(labelHash, sendHash);
    form->addRow(QString(), sendHashText);
    form->addRow(QString(), expiryLayout);
    form->addRow(QString(), sendExpiryText);

    QVBoxLayout* layout = new QVBoxLayout(page);
    layout->addLayout(form);
    layout->addLayout(buttonLayout);
    layout->addWidget(sendText);
    layout->addStretch(1);

    connect(sendChannel, SIGNAL(currentIndexChanged(int)), this, SLOT(updateSendForm()));
    connect(sendHash, SIGNAL(textChanged(QString)), this, SLOT(updateSendForm()));
    connect(sendExpires, SIGNAL(toggled(bool)), this, SLOT(updateSendForm()));
    connect(sendExpiry, SIGNAL(dateTimeChanged(QDateTime)), this, SLOT(updateSendForm()));
    connect(sendHash, &QLineEdit::returnPressed, [this]() { if (buttonSend->isEnabled()) sendClicked(); });
    connect(buttonSend, SIGNAL(clicked()), this, SLOT(sendClicked()));

    return page;
}

void MessagingPage::setBackend(MessagingBackend* _backend)
{
    if (backend)
        disconnect(backend, 0, this, 0);
    backend = _backend;
    if (backend) {
        connect(backend, SIGNAL(statusChanged()), this, SLOT(updateStatus()));
        connect(backend, SIGNAL(messagesChanged()), this, SLOT(reloadMessages()));
        connect(backend, SIGNAL(channelsChanged()), this, SLOT(reloadChannels()));
        connect(backend, SIGNAL(messagesArrived(QList<MessageEntry>)), this, SLOT(announce(QList<MessageEntry>)));
        connect(backend, SIGNAL(workProgress(int)), workProgress, SLOT(setValue(int)));
        connect(backend, SIGNAL(searchFinished(QStringList,QString)), this, SLOT(searchFinished(QStringList,QString)));
        connect(backend, SIGNAL(scanFinished(int,QString)), this, SLOT(scanFinished(int,QString)));
    }
    updateStatus();
}

void MessagingPage::showTab(int index)
{
    tabs()->setCurrentIndex(index);
}

void MessagingPage::showEvent(QShowEvent* event)
{
    AssetPage::showEvent(event);
    updateStatus();
}

void MessagingPage::updateStatus()
{
    if (!backend)
        return;

    setFeatureStatus(backend->status());
    reloadMessages();
    reloadChannels();
    updateSendForm();
}

void MessagingPage::updateEmptyTexts()
{
    if (!featureStatus().usable()) {
        messageView->setEmptyText(QString());
        channelView->setEmptyText(QString());
        return;
    }

    if (messageProxy->isFiltered())
        messageView->setEmptyText(tr("No message matches the filter."));
    else if (channelModel->rowCount() == 0)
        messageView->setEmptyText(tr("No messages. Subscribe to a channel to receive its messages."));
    else
        messageView->setEmptyText(tr("No messages yet. Messages that were sent before you subscribed can be found on the Channels page."));

    if (channelProxy->isFiltered())
        channelView->setEmptyText(tr("No channel in the list matches. Search the chain, or subscribe to the name that you have entered."));
    else
        channelView->setEmptyText(tr("No channels. Enter the name of an asset, for example the identity root of an X account, and search the chain for its channels."));
}

//
// Inbox
//

void MessagingPage::reloadMessages()
{
    if (!backend)
        return;

    const int selected = selectedMessage();
    const QString id = selected >= 0 ? messageModel->message(selected).id() : QString();

    messageModel->setMessages(featureStatus().usable() ? backend->messages() : QList<MessageEntry>());
    channelModel->setUnread(messageModel->unreadByChannel());
    buttonMarkAll->setEnabled(messageModel->unreadCount() > 0);

    // The channels that can be filtered for
    const QString channel = messageChannel->currentData().toString();
    const bool fBlocked = messageChannel->blockSignals(true);
    while (messageChannel->count() > 1)
        messageChannel->removeItem(1);
    for (const QString& name : messageModel->channels())
        messageChannel->addItem(name, name);
    const int index = messageChannel->findData(channel);
    messageChannel->setCurrentIndex(std::max(index, 0));
    messageChannel->blockSignals(fBlocked);
    if (index < 0)
        filterMessages();

    updateEmptyTexts();
    updateMessageButtons();
}

void MessagingPage::filterMessages()
{
    messageProxy->setFilter((MessageFilterProxy::Filter)messageFilter->currentData().toInt());
    messageProxy->setChannel(messageChannel->currentData().toString());
    messageProxy->setText(messageText->text());
    updateEmptyTexts();
}

int MessagingPage::selectedMessage() const
{
    const QModelIndexList rows = messageView->selectionModel() ? messageView->selectionModel()->selectedRows() : QModelIndexList();
    return rows.isEmpty() ? -1 : messageProxy->mapToSource(rows.first()).row();
}

void MessagingPage::messageSelected(const QModelIndex& index)
{
    const int row = messageProxy->mapToSource(index).row();
    if (!backend || row < 0)
        return;

    // Reading the details is reading the message. In the list of unread messages it would vanish under the cursor.
    const MessageEntry message = messageModel->message(row);
    if (message.status == MessageEntry::Unread && messageFilter->currentData().toInt() != MessageFilterProxy::Unread) {
        backend->setMessageStatus(message, MessageEntry::Read);
        reloadMessages();
    }
}

void MessagingPage::updateMessageButtons()
{
    const int row = selectedMessage();
    const bool fSelected = row >= 0;
    const MessageEntry message = fSelected ? messageModel->message(row) : MessageEntry();

    detailChannel->setText(message.channel);
    detailHash->setText(message.hash);
    detailTxid->setText(message.txid);
    QString time;
    if (fSelected) {
        time = tr("%1, block %2").arg(MessageTableModel::timeText(message.time)).arg(message.height);
        if (message.expires)
            time += message.isExpired(messageModel->now()) ? tr(", expired %1").arg(MessageTableModel::timeText(message.expires)) : tr(", expires %1").arg(MessageTableModel::timeText(message.expires));
        if (message.status == MessageEntry::Orphaned)
            time += tr(" (no longer in the chain)");
    }
    detailTime->setText(time);

    const bool fCanChange = fSelected && message.status != MessageEntry::Orphaned && message.status != MessageEntry::Error;
    const bool fHidden = message.status == MessageEntry::Hidden || message.status == MessageEntry::Spam;
    buttonCopyHash->setEnabled(fSelected);
    buttonCopyTxid->setEnabled(fSelected);
    buttonRead->setEnabled(fCanChange && !fHidden);
    buttonRead->setText(message.status == MessageEntry::Unread ? tr("Mark as &read") : tr("Mark as &unread"));
    buttonHide->setEnabled(fCanChange);
    buttonHide->setText(fHidden ? tr("Show again") : tr("Hide"));
    const bool fIpfs = fSelected && MessageEntry::isIpfsHash(message.hash);
    buttonOpen->setEnabled(fIpfs);
    buttonOpen->setToolTip(!fSelected || fIpfs ? tr("Open the file at the IPFS gateway in your browser. You are asked first.") : tr("This message is the ID of a transaction, not a file on IPFS"));
}

void MessagingPage::showMessageMenu(const QPoint& pos)
{
    const QModelIndex index = messageView->indexAt(pos);
    if (!index.isValid())
        return;

    QMenu menu(this);
    for (QPushButton* button : {buttonCopyHash, buttonCopyTxid, buttonRead, buttonHide, buttonOpen}) {
        QAction* action = menu.addAction(button->text());
        action->setEnabled(button->isEnabled());
        connect(action, SIGNAL(triggered()), button, SLOT(click()));
    }
    menu.exec(messageView->viewport()->mapToGlobal(pos));
}

void MessagingPage::copyHash()
{
    const int row = selectedMessage();
    if (row >= 0)
        GUIUtil::setClipboard(messageModel->message(row).hash);
}

void MessagingPage::copyTxid()
{
    const int row = selectedMessage();
    if (row >= 0)
        GUIUtil::setClipboard(messageModel->message(row).txid);
}

void MessagingPage::toggleRead()
{
    const int row = selectedMessage();
    if (row < 0 || !backend || !buttonRead->isEnabled())
        return;

    const MessageEntry message = messageModel->message(row);
    backend->setMessageStatus(message, message.status == MessageEntry::Unread ? MessageEntry::Read : MessageEntry::Unread);
    reloadMessages();
}

void MessagingPage::toggleHidden()
{
    const int row = selectedMessage();
    if (row < 0 || !backend || !buttonHide->isEnabled())
        return;

    const MessageEntry message = messageModel->message(row);
    const bool fHidden = message.status == MessageEntry::Hidden || message.status == MessageEntry::Spam;
    backend->setMessageStatus(message, fHidden ? MessageEntry::Read : MessageEntry::Hidden);
    reloadMessages();
}

void MessagingPage::markAllRead()
{
    if (!backend)
        return;

    for (int row = 0; row < messageModel->rowCount(); row++) {
        if (messageModel->message(row).status == MessageEntry::Unread)
            backend->setMessageStatus(messageModel->message(row), MessageEntry::Read);
    }
    reloadMessages();
}

QUrl MessagingPage::gatewayUrl(const QString& gateway, const QString& hash)
{
    if (!MessageEntry::isIpfsHash(hash) || !gateway.contains("%s"))
        return QUrl();

    const QUrl url(QString(gateway).replace("%s", hash), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "https" && url.scheme() != "http"))
        return QUrl();
    return url;
}

void MessagingPage::openWithGateway()
{
    const int row = selectedMessage();
    if (row < 0 || !backend)
        return;

    const MessageEntry message = messageModel->message(row);
    const QUrl url = gatewayUrl(backend->gatewayUrl(), message.hash);
    if (!url.isValid()) {
        QMessageBox::warning(this, tr("Open with gateway"), tr("The IPFS viewer in the options is not a web address that contains %s."), QMessageBox::Ok);
        return;
    }

    QMessageBox box(QMessageBox::Warning, tr("Open with gateway?"), tr("Open this address in your browser?"), QMessageBox::Yes | QMessageBox::No, this);
    box.setObjectName("openWithGateway");
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(url.toString() + "\n\n" +
        tr("Anyone who holds the token of %1 can send any file. It hasn't been checked, so treat it like a link from a stranger.").arg(message.channel) + "\n\n" +
        tr("%1 learns your network address and which message you open.").arg(url.host()));
    box.setDefaultButton(QMessageBox::No);
    box.setEscapeButton(QMessageBox::No);
    if (box.exec() == QMessageBox::Yes)
        urlOpener(url);
}

//
// Channels
//

void MessagingPage::reloadChannels()
{
    if (!backend)
        return;

    if (featureStatus().usable()) {
        const QStringList owned = backend->ownedChannels();
        channelModel->setChannels(backend->subscribedChannels(), owned, backend->walletChannels() + foundChannels);

        const QString channel = sendChannel->currentText();
        const bool fBlocked = sendChannel->blockSignals(true);
        sendChannel->clear();
        sendChannel->addItems(owned);
        sendChannel->setCurrentIndex(std::max(sendChannel->findText(channel), owned.isEmpty() ? -1 : 0));
        sendChannel->blockSignals(fBlocked);
    } else {
        channelModel->setChannels(QStringList(), QStringList(), QStringList());
        sendChannel->clear();
    }

    updateEmptyTexts();
    updateChannelButtons();
    updateSendForm();
}

void MessagingPage::filterChannels()
{
    channelProxy->setFilter((ChannelFilterProxy::Filter)channelFilter->currentData().toInt());
    channelProxy->setText(channelText->text());
    updateEmptyTexts();
    updateChannelButtons();
}

QStringList MessagingPage::selectedChannels() const
{
    QStringList names;
    if (channelView->selectionModel()) {
        for (const QModelIndex& index : channelView->selectionModel()->selectedRows())
            names.append(index.data(ChannelTableModel::NameRole).toString());
    }
    return names;
}

void MessagingPage::updateChannelButtons()
{
    bool fSubscribed = false;
    bool fNotSubscribed = false;
    const QStringList names = selectedChannels();
    for (const QString& name : names) {
        const int row = channelModel->rowOf(name);
        if (row < 0)
            continue;
        if (channelModel->channel(row).fSubscribed)
            fSubscribed = true;
        else
            fNotSubscribed = true;
    }

    bool fAnySubscribed = false;
    for (int row = 0; row < channelModel->rowCount(); row++)
        fAnySubscribed |= channelModel->channel(row).fSubscribed;

    const bool fWorking = backend && backend->isWorking();
    buttonSubscribe->setEnabled(names.isEmpty() ? !channelText->text().trimmed().isEmpty() : fNotSubscribed);
    buttonUnsubscribe->setEnabled(fSubscribed);
    buttonSearch->setEnabled(!fWorking && channelText->text().trimmed().size() >= 3);
    buttonScanChannels->setEnabled(!fWorking);
    buttonScanMessages->setEnabled(!fWorking && (names.isEmpty() ? fAnySubscribed : fSubscribed));
}

void MessagingPage::showChannelMenu(const QPoint& pos)
{
    if (!channelView->indexAt(pos).isValid())
        return;

    const QStringList names = selectedChannels();
    const int row = names.size() == 1 ? channelModel->rowOf(names.first()) : -1;

    QMenu menu(this);
    QAction* subscribe = menu.addAction(buttonSubscribe->text(), this, SLOT(subscribeClicked()));
    subscribe->setEnabled(buttonSubscribe->isEnabled());
    QAction* unsubscribe = menu.addAction(buttonUnsubscribe->text(), this, SLOT(unsubscribeClicked()));
    unsubscribe->setEnabled(buttonUnsubscribe->isEnabled());
    menu.addSeparator();
    QAction* show = menu.addAction(tr("Show &messages"), this, SLOT(showChannelMessages()));
    show->setEnabled(row >= 0);
    QAction* write = menu.addAction(tr("Send a m&essage..."), this, SLOT(writeToChannel()));
    write->setEnabled(row >= 0 && channelModel->channel(row).fOwned);
    menu.addAction(tr("&Copy name"), this, SLOT(copyChannel()));
    menu.exec(channelView->viewport()->mapToGlobal(pos));
}

void MessagingPage::subscribeClicked()
{
    if (!backend)
        return;

    QStringList names = selectedChannels();
    const bool fTyped = names.isEmpty();
    if (fTyped)
        names.append(channelText->text().trimmed());

    QStringList done;
    for (const QString& name : names) {
        QString channel;
        QString error;
        if (!backend->subscribe(name, channel, error)) {
            workText->setText(error);
            return;
        }
        done.append(channel);
    }

    // Nothing shows whether a name that was typed exists on the chain
    workText->setText(fTyped ? tr("Subscribed to %1. The wallet doesn't check that this channel exists.").arg(done.first()) : tr("Subscribed to %1.").arg(done.join(", ")));
    reloadChannels();
}

void MessagingPage::unsubscribeClicked()
{
    if (!backend)
        return;

    QStringList done;
    for (const QString& name : selectedChannels()) {
        const int row = channelModel->rowOf(name);
        if (row < 0 || !channelModel->channel(row).fSubscribed)
            continue;
        QString error;
        if (!backend->unsubscribe(name, error)) {
            workText->setText(error);
            break;
        }
        done.append(name);
        // So that it doesn't vanish from the list at once
        if (!foundChannels.contains(name))
            foundChannels.append(name);
    }
    if (!done.isEmpty())
        workText->setText(tr("Unsubscribed from %1.").arg(done.join(", ")));
    reloadChannels();
}

void MessagingPage::copyChannel()
{
    GUIUtil::setClipboard(selectedChannels().join("\n"));
}

void MessagingPage::showChannelMessages()
{
    const QStringList names = selectedChannels();
    if (names.size() != 1)
        return;

    int index = messageChannel->findData(names.first());
    if (index < 0) {
        messageChannel->addItem(names.first(), names.first());
        index = messageChannel->count() - 1;
    }
    messageChannel->setCurrentIndex(index);
    showTab(TAB_INBOX);
}

void MessagingPage::writeToChannel()
{
    const QStringList names = selectedChannels();
    if (names.size() != 1)
        return;

    sendChannel->setCurrentIndex(sendChannel->findText(names.first()));
    showTab(TAB_SEND);
    sendHash->setFocus();
}

void MessagingPage::setWorking(bool fWorking, const QString& text)
{
    workText->setText(text);
    workProgress->setVisible(fWorking);
    buttonCancel->setVisible(fWorking);
    updateChannelButtons();
}

void MessagingPage::searchClicked()
{
    if (!backend || !buttonSearch->isEnabled() || !backend->startSearch(channelText->text()))
        return;

    workProgress->setRange(0, 0); // how long it takes is not known
    setWorking(true, tr("Searching..."));
    buttonCancel->hide();
}

void MessagingPage::searchFinished(const QStringList& channels, const QString& error)
{
    workProgress->setRange(0, 100);
    if (!error.isEmpty()) {
        setWorking(false, tr("The search failed: %1").arg(error));
        return;
    }
    foundChannels = channels;
    setWorking(false, channels.isEmpty() ? tr("There is no channel with this name on the chain.") : tr("Channels found: %1").arg(channels.size()));
    channelFilter->setCurrentIndex(channelFilter->findData(ChannelFilterProxy::All));
    reloadChannels();
}

void MessagingPage::scanChannelsClicked()
{
    if (!backend || !backend->startChannelScan())
        return;

    fScanningMessages = false;
    workProgress->setValue(0);
    setWorking(true, tr("Reading the blocks for channels of this wallet..."));
}

void MessagingPage::scanMessagesClicked()
{
    if (!backend)
        return;

    QStringList channels;
    for (int row = 0; row < channelModel->rowCount(); row++) {
        const ChannelEntry& channel = channelModel->channel(row);
        if (channel.fSubscribed && (selectedChannels().isEmpty() || selectedChannels().contains(channel.name)))
            channels.append(channel.name);
    }
    if (channels.isEmpty() || !backend->startMessageScan(channels, scanHeight->value()))
        return;

    fScanningMessages = true;
    workProgress->setValue(0);
    setWorking(true, channels.size() == 1 ? tr("Reading the blocks for messages of %1...").arg(channels.first()) : tr("Reading the blocks for messages of %1 channels...").arg(channels.size()));
}

void MessagingPage::scanFinished(int found, const QString& error)
{
    const QString text = fScanningMessages ? tr("New messages: %1").arg(found) : tr("New channels: %1").arg(found);
    setWorking(false, error.isEmpty() ? tr("The scan has finished. %1").arg(text) : tr("%1. %2").arg(error, text));
    reloadMessages();
    reloadChannels();
}

//
// Notifications
//

void MessagingPage::loadNotifications()
{
    QSettings settings;
    const int nMode = settings.value("nMessageNotifyMode", ChannelTableModel::NotifyAll).toInt();
    const bool fNames = settings.value("fMessageNotifyNames", true).toBool();
    QSet<QString> channels;
    for (const QString& name : settings.value("strMessageNotifyChannels").toStringList())
        channels.insert(name);

    notifyMode->blockSignals(true);
    notifyNames->blockSignals(true);
    notifyMode->setCurrentIndex(std::max(notifyMode->findData(nMode), 0));
    notifyNames->setChecked(fNames);
    notifyMode->blockSignals(false);
    notifyNames->blockSignals(false);

    channelModel->setNotify(channels);
    channelModel->setNotifyMode((ChannelTableModel::NotifyMode)notifyMode->currentData().toInt());
    notifyNames->setEnabled(notifyMode->currentData().toInt() != ChannelTableModel::NotifyNone);
}

void MessagingPage::saveNotifications()
{
    const int nMode = notifyMode->currentData().toInt();
    channelModel->setNotifyMode((ChannelTableModel::NotifyMode)nMode);
    notifyNames->setEnabled(nMode != ChannelTableModel::NotifyNone);

    QSettings settings;
    settings.setValue("nMessageNotifyMode", nMode);
    settings.setValue("fMessageNotifyNames", notifyNames->isChecked());
    QStringList channels = channelModel->notify().values();
    channels.sort();
    settings.setValue("strMessageNotifyChannels", channels);
}

void MessagingPage::announce(const QList<MessageEntry>& messages)
{
    QStringList channels;
    int count = 0;
    for (const MessageEntry& entry : messages) {
        if (!channelModel->notifies(entry.channel) || entry.isExpired(messageModel->now()))
            continue;
        count++;
        if (!channels.contains(entry.channel))
            channels.append(entry.channel);
    }
    if (count == 0)
        return;

    QString text;
    if (!notifyNames->isChecked())
        text = tr("New messages: %1").arg(count);
    else if (channels.size() == 1)
        text = tr("%1: new messages: %2").arg(channels.first()).arg(count);
    else if (channels.size() <= 3)
        text = tr("New messages: %1 (%2)").arg(count).arg(channels.join(", "));
    else
        text = tr("New messages: %1, on %2 channels").arg(count).arg(channels.size());
    Q_EMIT message(tr("Messaging"), text, CClientUIInterface::MSG_INFORMATION);
}

//
// Send
//

QString MessagingPage::sendProblem() const
{
    if (!backend || !featureStatus().usable())
        return featureStatus().text;
    if (sendChannel->count() == 0)
        return tr("This wallet holds no owner token and no message channel, so it can't send. Sign in with X on the Home page to get your identity root (NAME and NAME!), then make a sub or a message channel (NAME~TAG) of it on the Create page.");
    return QString();
}

void MessagingPage::updateSendForm()
{
    const QString problem = sendProblem();
    const QString hash = sendHash->text().trimmed();
    const bool fHashValid = backend && backend->checkHash(hash);

    if (hash.isEmpty())
        sendHashText->setText(tr("Add the file to IPFS first; the wallet doesn't upload anything. Only hashes that start with Qm can be sent."));
    else if (!fHashValid)
        sendHashText->setText(tr("This is neither an IPFS hash (46 characters, starting with Qm) nor a transaction ID (64 hexadecimal digits)."));
    else if (MessageEntry::isIpfsHash(hash))
        sendHashText->setText(tr("Valid IPFS hash. It isn't checked that the file can be found."));
    else
        sendHashText->setText(tr("Valid transaction ID. It isn't checked that the transaction exists."));
    sendHash->setStyleSheet(hash.isEmpty() || fHashValid ? QString() : QString("QLineEdit {border: 2px solid %1;}").arg(XThemeCss("negative")));

    const bool fExpiryValid = !sendExpires->isChecked() || sendExpiry->dateTime() > QDateTime::currentDateTime();
    sendExpiry->setEnabled(sendExpires->isChecked());
    if (!fExpiryValid)
        sendExpiryText->setText(tr("The time of expiry has to be in the future."));
    else
        sendExpiryText->setText(sendExpires->isChecked() ? tr("Readers see the message as expired after this time. Nodes that receive the block later don't store it.") : QString());

    sendChannel->setEnabled(sendChannel->count() > 0);
    buttonSend->setEnabled(problem.isEmpty() && fHashValid && fExpiryValid);

    if (!problem.isEmpty())
        sendText->setText(problem);
    else if (backend && backend->isWalletLocked())
        sendText->setText(tr("The wallet is locked. You are asked for the passphrase when you send."));
    else if (sendText->property("result").toString().isEmpty())
        sendText->setText(QString());
    else
        sendText->setText(sendText->property("result").toString());
}

void MessagingPage::sendClicked()
{
    updateSendForm();
    if (!backend || !buttonSend->isEnabled())
        return;

    const QString channel = sendChannel->currentText();
    const QString hash = sendHash->text().trimmed();
    const qint64 expires = sendExpires->isChecked() ? sendExpiry->dateTime().toMSecsSinceEpoch() / 1000 : 0;
    sendText->setProperty("result", QString());

    if (backend->isSyncing()) {
        GUIUtil::SyncWarningMessage syncWarning(this);
        if (!syncWarning.showTransactionSyncWarningMessage())
            return;
    }

    std::shared_ptr<void> unlocked = backend->unlockWallet();
    if (!unlocked)
        return; // the user didn't want to

    QString error;
    std::unique_ptr<PendingMessage> pending = backend->prepareMessage(channel, hash, expires, error);
    if (!pending) {
        QMessageBox::critical(this, tr("Send message"), tr("The message couldn't be created: %1").arg(error), QMessageBox::Ok);
        return;
    }

    QString question = tr("Send this message?");
    question += "<hr /><table>";
    question += QString("<tr><td>%1&nbsp;</td><td><b>%2</b></td></tr>").arg(tr("Channel:"), GUIUtil::HtmlEscape(channel));
    question += QString("<tr><td>%1&nbsp;</td><td>%2</td></tr>").arg(tr("Message:"), GUIUtil::HtmlEscape(hash));
    question += QString("<tr><td>%1&nbsp;</td><td>%2</td></tr>").arg(tr("Expires:"), expires ? MessageTableModel::timeText(expires) : tr("Never"));
    question += QString("<tr><td>%1&nbsp;</td><td><b>%2</b> (%3 kB)</td></tr>").arg(tr("Fee:"), GUIUtil::HtmlEscape(backend->formatAmount(pending->fee))).arg(QString::number(pending->size / 1000.0));
    question += "</table><hr />";
    question += tr("The message is public and not encrypted, and it can't be taken back. The token of the channel is sent back to the address that holds it.");

    SendConfirmationDialog confirmation(tr("Confirm message"), question, confirmDelay, this);
    confirmation.setObjectName("confirmMessage");
    confirmation.exec();
    if (confirmation.result() != QMessageBox::Yes)
        return;

    QString txid;
    if (!backend->sendMessage(*pending, txid, error)) {
        QMessageBox::critical(this, tr("Send message"), tr("The message couldn't be sent: %1").arg(error), QMessageBox::Ok);
        return;
    }

    sendHash->clear();
    sendText->setProperty("result", tr("Message sent on %1. It is shown in the inbox when a block contains it. Transaction: %2").arg(channel, txid));
    updateSendForm();
}
